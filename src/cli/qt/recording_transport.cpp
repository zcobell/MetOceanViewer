// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/qt/recording_transport.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/io/error.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/transport.hpp"

namespace mov::cli::qt {

namespace {

/// The exchange of a refused request: its completion, queued, is dropped
/// when the exchange is aborted first.
class RefusedControl final : public providers::ExchangeControl {
 public:
  explicit RefusedControl(std::shared_ptr<bool> live)
      : live_{std::move(live)} {}
  void abort() noexcept override { *live_ = false; }

 private:
  std::shared_ptr<bool> live_;
};

QJsonObject entry_of(const RecordedExchange& e, const QString& body_path) {
  QJsonObject o;
  o.insert(QStringLiteral("url"), e.url);
  o.insert(QStringLiteral("status"), e.status);
  if (not e.content_type.isEmpty()) {
    o.insert(QStringLiteral("content_type"), QString::fromUtf8(e.content_type));
  }
  if (not e.etag.isEmpty()) {
    o.insert(QStringLiteral("etag"), QString::fromUtf8(e.etag));
  }
  if (e.retry_after_seconds) {
    o.insert(QStringLiteral("retry_after"),
             QString::number(*e.retry_after_seconds));
  }
  o.insert(QStringLiteral("body"), body_path);
  return o;
}

std::expected<void, io::Error> write_bytes(const std::filesystem::path& path,
                                           const QByteArray& bytes) {
  return io::write_file_atomic(
      path, [&bytes](std::ostream& out) -> std::expected<void, io::Error> {
        out.write(bytes.constData(),
                  static_cast<std::streamsize>(bytes.size()));
        return {};
      });
}

bool cassette_name(std::string_view name) {
  return not name.empty() and std::ranges::all_of(name, [](char c) {
    return (c >= 'a' and c <= 'z') or (c >= '0' and c <= '9') or c == '_';
  });
}

/// Whether `text` is all characters of which `is`.
template <class Is>
bool all_are(std::string_view text, Is is) {
  return not text.empty() and std::ranges::all_of(text, is);
}

/// Whether `name` is a body's: bodyN[-<16 hex>].json or .txt.
bool body_name(std::string_view name) {
  constexpr std::string_view prefix{"body"};
  if (not name.starts_with(prefix)) {
    return false;
  }
  name.remove_prefix(prefix.size());
  const auto dot = name.find('.');
  if (dot == std::string_view::npos) {
    return false;
  }
  const std::string_view ext = name.substr(dot);
  const std::string_view stem = name.substr(0, dot);
  const auto dash = stem.find('-');
  const std::string_view digits = stem.substr(0, dash);
  const std::string_view hash = dash == std::string_view::npos
                                    ? std::string_view{}
                                    : stem.substr(dash + 1);
  const auto digit = [](char c) { return c >= '0' and c <= '9'; };
  const auto hex = [&](char c) { return digit(c) or (c >= 'a' and c <= 'f'); };
  return all_are(digits, digit) and
         (dash == std::string_view::npos or
          (hash.size() == 16 and all_are(hash, hex))) and
         (ext == ".json" or ext == ".txt");
}

/// FNV-1a over `bytes`: a body's name carries it, so a new recording never
/// writes over a body the old exchanges.json still names.
std::uint64_t fnv1a(const QByteArray& bytes) noexcept {
  std::uint64_t h = 0xcbf29ce484222325ULL;
  for (const char c : bytes) {
    h ^= static_cast<std::uint8_t>(c);
    h *= 0x100000001b3ULL;
  }
  return h;
}

/// The bodies of an earlier recording in `dir` that the new one does not
/// have (`keep`): a shorter recording would leave them beside its
/// exchanges.json.
std::expected<void, io::Error> remove_stale_bodies(
    const std::filesystem::path& dir,
    const std::vector<std::filesystem::path>& keep) {
  std::error_code ec;
  std::vector<std::filesystem::path> old;
  for (std::filesystem::directory_iterator it{dir, ec}, end;
       not ec and it != end; it.increment(ec)) {
    if (body_name(it->path().filename().generic_string()) and
        std::ranges::find(keep, it->path()) == keep.end()) {
      old.push_back(it->path());
    }
  }
  for (const auto& path : old) {
    if (not ec) {
      std::filesystem::remove(path, ec);
    }
  }
  if (ec) {
    return std::unexpected{io::Error{
        io::FileError{.op = io::FileOp::remove, .path = dir, .ec = ec}}};
  }
  return {};
}

}  // namespace

bool names_api_key(std::string_view text) noexcept {
  constexpr std::string_view api{"api"};
  constexpr std::string_view key{"key"};
  const auto starts_with = [](std::string_view s, std::string_view word) {
    return core::ascii::equal_ignore_case(s.substr(0, word.size()), word);
  };
  return std::ranges::any_of(
      std::views::iota(std::size_t{0}, text.size()), [&](std::size_t i) {
        std::string_view rest = text.substr(i);
        if (not starts_with(rest, api)) {
          return false;
        }
        rest.remove_prefix(api.size());
        if (rest.starts_with('-') or rest.starts_with('_')) {
          rest.remove_prefix(1);
        }
        return starts_with(rest, key);
      });
}

RecordingTransport::RecordingTransport(
    std::unique_ptr<providers::Transport> inner,
    std::shared_ptr<Recording> recording)
    : inner_{std::move(inner)}, recording_{std::move(recording)} {}

RecordingTransport::~RecordingTransport() = default;

providers::Exchange RecordingTransport::open(providers::HttpRequest request,
                                             QObject* receiver, Done done,
                                             Received received) {
  const QString url = request.url.toString(QUrl::FullyEncoded);
  if (request.api_key or names_api_key(url.toStdString()) or
      request.url.scheme() != QStringLiteral("https")) {
    recording_->refused_key = true;
    auto live = std::make_shared<bool>(true);
    QMetaObject::invokeMethod(
        receiver,
        [live, done = std::move(done)] {
          if (*live) {
            done(providers::Completion{fetch::TransportErrc::other});
          }
        },
        Qt::QueuedConnection);
    return providers::Exchange{std::make_unique<RefusedControl>(live)};
  }
  return inner_->start(
      std::move(request), receiver,
      [recording = recording_, url,
       done = std::move(done)](providers::Completion completion) {
        const auto* a = std::get_if<providers::Answered>(&completion);
        if (a != nullptr and not recording->closed) {
          recording->exchanges.push_back(RecordedExchange{
              .url = url,
              .status = a->response.status,
              .content_type = a->content_type,
              .etag = a->etag ? QByteArray::fromStdString(
                                    std::string{a->etag->view()})
                              : QByteArray{},
              .retry_after_seconds =
                  a->response.retry_after
                      ? std::optional<std::int64_t>{a->response.retry_after
                                                        ->count()}
                      : std::nullopt,
              .body = a->body});
        }
        done(std::move(completion));
      },
      std::move(received));
}

std::expected<void, SaveError> save_cassette(const std::filesystem::path& dir,
                                             const Recording& recording,
                                             const core::StopToken& stop) {
  const std::string name = dir.filename().generic_string();
  if (not cassette_name(name)) {
    return std::unexpected{SaveError{SaveErrc::bad_name}};
  }
  if (recording.refused_key) {
    return std::unexpected{SaveError{SaveErrc::names_key}};
  }
  QJsonArray exchanges;
  std::vector<std::pair<std::filesystem::path, const QByteArray*>> bodies;
  for (std::size_t i = 0; i < recording.exchanges.size(); ++i) {
    const RecordedExchange& e = recording.exchanges[i];
    const std::string body_name =
        std::format("body{}-{:016x}{}", i + 1, fnv1a(e.body),
                    e.content_type.contains("json") ? ".json" : ".txt");
    exchanges.append(
        entry_of(e, QString::fromStdString(std::format(
                        "providers/cassettes/{}/{}", name, body_name))));
    bodies.emplace_back(dir / body_name, &e.body);
  }
  QJsonObject root;
  root.insert(QStringLiteral("exchanges"), exchanges);
  const QByteArray text = QJsonDocument{root}.toJson(QJsonDocument::Indented);
  if (names_api_key(std::string_view{text.constData(),
                                     static_cast<std::size_t>(text.size())})) {
    return std::unexpected{SaveError{SaveErrc::names_key}};
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    return std::unexpected{SaveError{io::Error{
        io::FileError{.op = io::FileOp::create, .path = dir, .ec = ec}}}};
  }
  // The new files first, each atomically, then the stale bodies. A body's
  // name carries its hash, so a new body never replaces one the old
  // exchanges.json names with other bytes: a stop or a failure part way
  // leaves the old recording whole.
  const auto stopped = [] {
    return std::unexpected{SaveError{io::Error{io::Cancelled{}}}};
  };
  std::vector<std::filesystem::path> kept;
  kept.reserve(bodies.size());
  for (const auto& [path, bytes] : bodies) {
    if (stop.stop_requested()) {
      return stopped();
    }
    if (auto written = write_bytes(path, *bytes); not written) {
      return std::unexpected{SaveError{std::move(written).error()}};
    }
    kept.push_back(path);
  }
  if (stop.stop_requested()) {
    return stopped();
  }
  if (auto written = write_bytes(dir / "exchanges.json", text); not written) {
    return std::unexpected{SaveError{std::move(written).error()}};
  }
  if (auto removed = remove_stale_bodies(dir, kept); not removed) {
    return std::unexpected{SaveError{std::move(removed).error()}};
  }
  return {};
}

}  // namespace mov::cli::qt
