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
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <ostream>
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

/// Whether `name` is bodyN.json or bodyN.txt.
bool body_name(std::string_view name) {
  constexpr std::string_view prefix{"body"};
  if (not name.starts_with(prefix)) {
    return false;
  }
  name.remove_prefix(prefix.size());
  const auto dot = name.find('.');
  if (dot == 0 or dot == std::string_view::npos) {
    return false;
  }
  const std::string_view digits = name.substr(0, dot);
  const std::string_view ext = name.substr(dot);
  return std::ranges::all_of(digits,
                             [](char c) { return c >= '0' and c <= '9'; }) and
         (ext == ".json" or ext == ".txt");
}

/// The bodies of an earlier recording in `dir`: a shorter recording would
/// leave them beside its exchanges.json.
std::expected<void, io::Error> remove_old_bodies(
    const std::filesystem::path& dir) {
  std::error_code ec;
  std::vector<std::filesystem::path> old;
  for (std::filesystem::directory_iterator it{dir, ec}, end;
       not ec and it != end; it.increment(ec)) {
    if (body_name(it->path().filename().generic_string())) {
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
  for (std::size_t i = 0; i + api.size() <= text.size(); ++i) {
    if (not core::ascii::equal_ignore_case(text.substr(i, api.size()), api)) {
      continue;
    }
    std::size_t j = i + api.size();
    if (j < text.size() and (text[j] == '-' or text[j] == '_')) {
      ++j;
    }
    if (j + key.size() <= text.size() and
        core::ascii::equal_ignore_case(text.substr(j, key.size()), key)) {
      return true;
    }
  }
  return false;
}

RecordingTransport::RecordingTransport(
    std::unique_ptr<providers::Transport> inner,
    std::shared_ptr<Recording> recording)
    : inner_{std::move(inner)}, recording_{std::move(recording)} {}

RecordingTransport::~RecordingTransport() = default;

providers::Exchange RecordingTransport::start(providers::HttpRequest request,
                                              QObject* receiver, Done done) {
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
      });
}

std::expected<void, SaveError> save_cassette(const std::filesystem::path& dir,
                                             const Recording& recording) {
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
    const std::string body_name = std::format(
        "body{}{}", i + 1, e.content_type.contains("json") ? ".json" : ".txt");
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
  if (auto removed = remove_old_bodies(dir); not removed) {
    return std::unexpected{SaveError{std::move(removed).error()}};
  }
  for (const auto& [path, bytes] : bodies) {
    if (auto written = write_bytes(path, *bytes); not written) {
      return std::unexpected{SaveError{std::move(written).error()}};
    }
  }
  if (auto written = write_bytes(dir / "exchanges.json", text); not written) {
    return std::unexpected{SaveError{std::move(written).error()}};
  }
  return {};
}

}  // namespace mov::cli::qt
