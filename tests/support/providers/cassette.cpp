// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/test/providers/cassette.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "mov/fetch/policy.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/scratch_dir.hpp"

namespace mov::test::providers {

namespace {

[[nodiscard]] std::filesystem::path cassette_dir() {
  return mov::test::fixture("providers/cassettes");
}

[[nodiscard]] QByteArray bytes_of(const std::string& path) {
  return QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture(path)));
}

[[nodiscard]] FakeResponse response_of(const QJsonObject& o) {
  FakeAnswer r;
  r.status = o.value("status").toInt(200);
  if (o.contains("body")) {
    r.body = bytes_of(o.value("body").toString().toStdString());
  }
  r.content_type = o.value("content_type").toString().toUtf8();
  r.etag = o.value("etag").toString().toUtf8();
  if (o.contains("retry_after")) {
    r.retry_after = o.value("retry_after").toString().toStdString();
  }
  if (o.contains("date")) {
    r.date = o.value("date").toString().toStdString();
  }
  return FakeResponse{.what = std::move(r)};
}

}  // namespace

Cassette Cassette::load(const std::string& name) {
  const std::string text = Cassette::text(name);
  QJsonParseError error{};
  const QJsonDocument doc =
      QJsonDocument::fromJson(QByteArray::fromStdString(text), &error);
  if (doc.isNull() or not doc.isObject()) {
    throw std::runtime_error("cassette " + name + ": " +
                             error.errorString().toStdString());
  }
  Cassette c;
  for (const QJsonValue v : doc.object().value("exchanges").toArray()) {
    const QJsonObject o = v.toObject();
    c.state_->answers[o.value("url").toString()].push_back(response_of(o));
  }
  return c;
}

FakeTransport::Script Cassette::script() const {
  return [state = state_](const HttpRequest& request) {
    const QString url = request.url.toString(QUrl::FullyEncoded);
    auto it = state->answers.find(url);
    if (it == state->answers.end() or it->second.empty()) {
      state->unmatched.push_back(url);
      return FakeResponse{.what = fetch::TransportErrc::connection_refused};
    }
    FakeResponse r = std::move(it->second.front());
    it->second.erase(it->second.begin());
    return r;
  };
}

std::vector<QString> Cassette::unmatched() const { return state_->unmatched; }

std::size_t Cassette::unused() const {
  std::size_t n = 0;
  for (const auto& entry : state_->answers) {
    n += entry.second.size();
  }
  return n;
}

std::vector<std::string> Cassette::all() {
  std::vector<std::string> names;
  for (const auto& entry :
       std::filesystem::directory_iterator{cassette_dir()}) {
    if (entry.is_directory()) {
      names.push_back(entry.path().filename().string());
    }
  }
  std::ranges::sort(names);
  return names;
}

std::string Cassette::text(const std::string& name) {
  return mov::test::read_bytes(cassette_dir() / name / "exchanges.json");
}

}  // namespace mov::test::providers
