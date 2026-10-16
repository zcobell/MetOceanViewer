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

#include "mov/fetch/machine.hpp"
#include "mov/fetch/origin.hpp"

namespace mov::providers {

/// One HTTP GET as the transport sends it.
struct HttpRequest {
  QUrl url;
  fetch::Origin origin;
  QByteArray user_agent;
  /// X-Api-Key: set by the Network for Origin::usgs only, never a URL
  /// parameter.
  std::optional<QByteArray> api_key = std::nullopt;
  std::optional<QByteArray> if_none_match = std::nullopt;
};

/// What came back: the outcome the machine sees, and the body and the
/// headers the parse reads (the body decompressed when the server sent
/// Content-Encoding).
struct Completion {
  fetch::Outcome outcome;
  QByteArray body{};
  QByteArray content_type{};
  QByteArray etag{};
};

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
