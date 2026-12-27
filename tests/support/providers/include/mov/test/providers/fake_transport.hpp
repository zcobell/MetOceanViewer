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
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/fetch/policy.hpp"
#include "mov/providers/transport.hpp"

namespace mov::test::providers {

using mov::providers::Completion;
using mov::providers::Exchange;
using mov::providers::HttpRequest;
using mov::providers::Transport;

/// A scripted HTTP answer.
struct FakeAnswer {
  int status = 200;
  QByteArray body{};
  QByteArray content_type = "application/json";
  QByteArray etag{};
  /// Raw Retry-After and Date headers, read as QnamTransport reads them.
  std::optional<std::string> retry_after = std::nullopt;
  std::optional<std::string> date = std::nullopt;
  std::optional<std::int64_t> rate_remaining = std::nullopt;
};

/// Answered only when the test calls FakeTransport::complete (or never).
struct Hang {};

/// What a request gets, and when: an answer or a failure below HTTP, after
/// a delay or on the test's word.
struct FakeResponse {
  std::variant<FakeAnswer, fetch::TransportErrc> what{FakeAnswer{}};
  std::variant<std::chrono::milliseconds, Hang> when{
      std::chrono::milliseconds{0}};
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

  [[nodiscard]] std::shared_ptr<FakeLog> log() const { return log_; }

  /// Answers the oldest hanging exchange whose URL contains `url_part`
  /// with `response` (queued on its receiver, like any answer); false when
  /// none is hanging. The test decides the order of completions, so no
  /// timer races another.
  [[nodiscard]] bool complete(const QString& url_part,
                              const FakeResponse& response);
  /// Answers every hanging exchange as `script` answers its request; false
  /// when none is hanging.
  [[nodiscard]] bool complete_all(const Script& script);
  /// Reports `bytes` of body arriving on the oldest hanging exchange whose
  /// URL contains `url_part` (queued on its receiver, as a real transport's
  /// reads are); false when none is hanging.
  [[nodiscard]] bool receive(const QString& url_part, std::uint64_t bytes);
  /// Hanging exchanges not yet answered or aborted.
  [[nodiscard]] std::size_t hanging() const;

 private:
  [[nodiscard]] Exchange open(HttpRequest request, QObject* receiver, Done done,
                              Received received) override;

  struct Hanging;
  Script script_;
  std::shared_ptr<FakeLog> log_;
  std::vector<Hanging> hanging_;
};

}  // namespace mov::test::providers
