// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The seam between the jobs and HTTP (docs/providers-design.md §6.1, §6.2):
// a request goes in, one completion comes out, later, on the receiver's
// thread. QnamTransport is the real one; the tests replace it.

#include <QByteArray>
#include <QObject>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::providers {

/// One HTTP GET as the transport sends it.
struct HttpRequest {
  QUrl url;
  fetch::Origin origin;
  QByteArray user_agent;
  /// X-Api-Key: set by the Network for Origin::usgs only, never a URL
  /// parameter. The transport reveals it into the header, the one place.
  std::optional<ApiKey> api_key = std::nullopt;
  std::optional<fetch::EntityTag> if_none_match = std::nullopt;
};

/// A response: the status and the headers the machine reads, and the body
/// and headers the parse reads (the body decompressed when the server sent
/// Content-Encoding).
struct Answered {
  fetch::Response response;
  QByteArray body{};
  QByteArray content_type{};
  std::optional<fetch::EntityTag> etag{};
};

/// What came back: a response, or a failure below HTTP.
using Completion = std::variant<Answered, fetch::TransportErrc>;

/// The machine's view of a completion.
[[nodiscard]] inline fetch::Outcome outcome_of(const Completion& c) {
  return std::visit(
      core::Overloaded{
          [](const Answered& a) { return fetch::Outcome{a.response}; },
          [](fetch::TransportErrc e) { return fetch::Outcome{e}; }},
      c);
}

/// How a transport aborts one exchange. Its implementations live with the
/// transport.
class ExchangeControl {
 public:
  ExchangeControl() = default;
  ExchangeControl(const ExchangeControl&) = delete;
  ExchangeControl& operator=(const ExchangeControl&) = delete;
  ExchangeControl(ExchangeControl&&) = delete;
  ExchangeControl& operator=(ExchangeControl&&) = delete;
  virtual ~ExchangeControl() = default;
  /// Stops the exchange; its completion is never delivered after this.
  virtual void abort() noexcept = 0;
};

/// One exchange in flight, owned by its job. Move-only; destroying it
/// aborts the exchange, and after an abort its completion is never
/// delivered (Br B1). An exchange that already completed aborts nothing.
class Exchange {
 public:
  explicit Exchange(std::unique_ptr<ExchangeControl> control)
      : control_{std::move(control)} {}
  Exchange(const Exchange&) = delete;
  Exchange& operator=(const Exchange&) = delete;
  Exchange(Exchange&&) noexcept = default;
  Exchange& operator=(Exchange&& other) noexcept {
    if (this != &other) {
      abort();
      control_ = std::move(other.control_);
    }
    return *this;
  }
  ~Exchange() { abort(); }

  void abort() noexcept {
    if (control_) {
      control_->abort();
      control_.reset();
    }
  }

 private:
  std::unique_ptr<ExchangeControl> control_;
};

/// Sends requests. Contract: `done` is called at most once per exchange,
/// always posted to `receiver`'s thread (queued), never from inside start()
/// or abort(), never after the Exchange is aborted or destroyed, and not
/// after `receiver` is destroyed.
class Transport {
 public:
  using Done = std::function<void(Completion)>;

  Transport() = default;
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;
  Transport(Transport&&) = delete;
  Transport& operator=(Transport&&) = delete;
  virtual ~Transport() = default;

  [[nodiscard]] virtual Exchange start(HttpRequest request, QObject* receiver,
                                       Done done) = 0;
};

}  // namespace mov::providers
