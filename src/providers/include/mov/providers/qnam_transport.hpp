// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstddef>
#include <memory>

#include "mov/fetch/limits.hpp"
#include "mov/providers/transport.hpp"

class QNetworkAccessManager;

namespace mov::providers {

/// The transport over QNetworkAccessManager (docs/providers-design.md §6.2).
/// Lives on, and is used from, the Network's thread only.
///
/// - Each reply is owned by its Exchange alone (B23): unparented, deleted
///   later when the exchange ends or is aborted.
/// - Redirects: UserVerifiedRedirectPolicy, at most 3; a redirect is
///   followed only to the request's own scheme, host and port (so never
///   from https to http, nor to another server); any other is
///   refused (redirect_refused) before a byte is sent there, so no header,
///   the API key included, leaves the origin (§1.5's probe: raw headers
///   follow redirects). One of a form is followed only if it keeps the form
///   (307, 308).
/// - Limits (fetch::ExchangeLimits): Qt's transfer timeout is the
///   inactivity timeout; fetch::ThroughputCheck judges the decompressed
///   bytes read at every readyRead (too_slow, body_too_large); the
///   decompression safety threshold is the body cap, and Qt's refusal of a
///   compressed body (UnknownContentError with Content-Encoding) is
///   body_too_large too.
/// - Any reply that carries an HTTP status is a Response (the machine
///   classifies it); Retry-After is read against the response's Date
///   (fetch::retry_after); X-RateLimit-Remaining is passed on.
/// - TLS: the system trust store; nothing turns verification off.
class QnamTransport final : public Transport {
 public:
  explicit QnamTransport(fetch::ExchangeLimits limits = {});
  QnamTransport(const QnamTransport&) = delete;
  QnamTransport& operator=(const QnamTransport&) = delete;
  QnamTransport(QnamTransport&&) = delete;
  QnamTransport& operator=(QnamTransport&&) = delete;
  ~QnamTransport() override;

  /// Replies that exist (not yet deleted): 0 once every exchange is over
  /// and the deferred deletions ran (the B23 test).
  [[nodiscard]] std::size_t live_replies() const noexcept;
  /// The manager, for the B23 test's look at its children.
  [[nodiscard]] const QObject& manager() const noexcept;

 private:
  [[nodiscard]] Exchange open(HttpRequest request, QObject* receiver, Done done,
                              Received received) override;

  fetch::ExchangeLimits limits_;
  std::unique_ptr<QNetworkAccessManager> manager_;
  std::shared_ptr<std::size_t> live_;
};

}  // namespace mov::providers
