// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The transport the Qt tier replaces QnamTransport with
// (docs/providers-design.md §10.2): each request is answered by a script,
// after a delay or never (a hang), always queued on the receiver's thread.
// Its log outlives it (the Network owns the transport), so a test can read
// what was sent, aborted and completed, and in what order.

#include <QByteArray>
#include <QObject>
#include <QString>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mov/fetch/policy.hpp"
#include "mov/providers/transport.hpp"

namespace mov::providers::test {

/// A scripted answer.
struct FakeResponse {
  int status = 200;
  QByteArray body{};
  QByteArray content_type = "application/json";
  QByteArray etag{};
  /// Raw Retry-After and Date headers, read as QnamTransport reads them.
  std::optional<std::string> retry_after = std::nullopt;
  std::optional<std::string> date = std::nullopt;
  std::optional<std::int64_t> rate_remaining = std::nullopt;
  /// A failure below HTTP instead of a response.
  std::optional<fetch::TransportErrc> error = std::nullopt;
  std::chrono::milliseconds delay{0};
  /// Never answer (until aborted).
  bool hang = false;
};

/// What happened, in order.
struct FakeLog {
  enum class Kind : std::uint8_t { started, completed, aborted, destroyed };
  struct Entry {
    Kind kind;
    QString url;
  };
  std::vector<HttpRequest> requests;
  std::vector<Entry> events;
  std::size_t live = 0;

  [[nodiscard]] std::size_t count(Kind k) const;
  /// The request URLs, fully encoded.
  [[nodiscard]] std::vector<QString> urls() const;
};

class FakeTransport final : public Transport {
 public:
  using Script = std::function<FakeResponse(const HttpRequest&)>;

  explicit FakeTransport(Script script);
  FakeTransport(const FakeTransport&) = delete;
  FakeTransport& operator=(const FakeTransport&) = delete;
  FakeTransport(FakeTransport&&) = delete;
  FakeTransport& operator=(FakeTransport&&) = delete;
  ~FakeTransport() override;

  [[nodiscard]] Exchange start(HttpRequest request, QObject* receiver,
                               Done done) override;

  [[nodiscard]] std::shared_ptr<FakeLog> log() const { return log_; }

 private:
  Script script_;
  std::shared_ptr<FakeLog> log_;
};

}  // namespace mov::providers::test
