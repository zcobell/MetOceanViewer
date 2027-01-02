// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/qnam_transport.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/fetch/limits.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/providers/detail/same_origin.hpp"
#include "mov/providers/transport.hpp"

namespace mov::providers {

namespace detail {

bool same_origin(const QUrl& request, const QUrl& target) {
  constexpr int https_port = 443;
  constexpr int http_port = 80;
  const auto port = [](const QUrl& u) {
    return u.port(
        u.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0
            ? https_port
            : http_port);
  };
  return request.scheme().compare(target.scheme(), Qt::CaseInsensitive) == 0 and
         request.host().compare(target.host(), Qt::CaseInsensitive) == 0 and
         port(request) == port(target);
}

}  // namespace detail

namespace {

/// The most redirects one exchange follows (§6.2).
constexpr int max_redirects = 3;

/// One exchange's state, shared by its control (which owns it) and the
/// reply's handlers (which hold it weakly).
struct State {
  /// Deleted at once by an abort, later (deleteLater) when the reply
  /// finished: on_finished runs inside the reply's own signal.
  std::unique_ptr<QNetworkReply> reply;
  QUrl url;
  bool has_form;
  fetch::Origin origin;
  QPointer<QObject> receiver;
  Transport::Done done;
  Transport::Received received;
  fetch::ThroughputCheck check;
  QElapsedTimer clock;
  QByteArray body;
  /// Why the transport itself aborted the reply (a refused redirect, the
  /// throughput floor, the body cap).
  std::optional<fetch::TransportErrc> failure;
  /// The handlers' connections, cut before any abort (QNetworkReply::abort
  /// emits finished at once).
  std::array<QMetaObject::Connection, 3> connections;
  /// The completion was taken (posted) or the exchange aborted.
  bool over = false;
  bool aborted = false;

  void disconnect() {
    for (const auto& c : connections) {
      QObject::disconnect(c);
    }
  }
};

[[nodiscard]] std::string_view view(const QByteArray& bytes) {
  return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

[[nodiscard]] std::optional<std::int64_t> integer_header(
    const QByteArray& value) {
  const QByteArray trimmed = value.trimmed();  // the view's: it must outlive it
  const std::string_view text = view(trimmed);
  std::int64_t out = 0;
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), out);
  if (ec != std::errc{} or end != text.data() + text.size() or text.empty()) {
    return std::nullopt;
  }
  return out;
}

[[nodiscard]] fetch::TransportErrc transport_error(
    QNetworkReply::NetworkError error) {
  using E = QNetworkReply::NetworkError;
  using fetch::TransportErrc;
  switch (error) {
    case E::OperationCanceledError:  // Qt's transfer timeout aborts so
    case E::TimeoutError:
      return TransportErrc::inactivity_timeout;
    case E::ConnectionRefusedError:
      return TransportErrc::connection_refused;
    case E::RemoteHostClosedError:
    case E::NetworkSessionFailedError:
    case E::TemporaryNetworkFailureError:
    case E::ProxyConnectionClosedError:
      return TransportErrc::connection_closed;
    case E::HostNotFoundError:
      return TransportErrc::host_not_found;
    case E::SslHandshakeFailedError:
      return TransportErrc::tls;
    case E::TooManyRedirectsError:
    case E::InsecureRedirectError:
      return TransportErrc::redirect_refused;
    default:
      return TransportErrc::other;
  }
}

/// The response of a reply that carries an HTTP status.
[[nodiscard]] Answered answered(QNetworkReply& reply, int status,
                                QByteArray body) {
  const QByteArray date = reply.rawHeader("Date");
  const std::optional<std::string_view> date_text =
      date.isEmpty() ? std::nullopt
                     : std::optional<std::string_view>{view(date)};
  const auto bytes = static_cast<std::uint64_t>(body.size());
  return Answered{
      .response =
          fetch::Response{
              .status = status,
              .retry_after =
                  reply.hasRawHeader("Retry-After")
                      ? fetch::retry_after(view(reply.rawHeader("Retry-After")),
                                           date_text)
                      : std::nullopt,
              .rate_remaining =
                  reply.hasRawHeader("X-RateLimit-Remaining")
                      ? integer_header(reply.rawHeader("X-RateLimit-Remaining"))
                      : std::nullopt,
              .bytes = bytes},
      .body = std::move(body),
      .content_type = reply.rawHeader("Content-Type"),
      .etag = fetch::EntityTag::make(view(reply.rawHeader("ETag")))};
}

/// The completion of a finished reply.
[[nodiscard]] Completion completion_of(QNetworkReply& reply, State& s) {
  const QNetworkReply::NetworkError error = reply.error();
  if (s.failure) {
    return *s.failure;
  }
  if (error == QNetworkReply::TooManyRedirectsError or
      error == QNetworkReply::InsecureRedirectError) {
    return fetch::TransportErrc::redirect_refused;
  }
  // Errors below HTTP (Qt numbers them 1-199) win over a status already
  // received: the body is cut (a timeout, a dropped connection).
  constexpr int last_network_error = 199;
  if (error != QNetworkReply::NoError and
      static_cast<int>(error) <= last_network_error) {
    return transport_error(error);
  }
  const QVariant status =
      reply.attribute(QNetworkRequest::HttpStatusCodeAttribute);
  if (not status.isValid()) {
    return transport_error(error);
  }
  // Qt refuses a compressed body past the decompression threshold with
  // UnknownContentError (299), the status kept. It also reports statuses it
  // has no error for (a 429 among them) as 299. So the cap applies to a
  // body the machine reads (fetch::reads_body); any other
  // status is a response for the machine, its Retry-After included.
  if (error == QNetworkReply::UnknownContentError and
      reply.hasRawHeader("Content-Encoding") and
      fetch::reads_body(fetch::classify(s.origin, status.toInt()))) {
    return fetch::TransportErrc::body_too_large;
  }
  return answered(reply, status.toInt(), std::move(s.body));
}

/// The decompressed bytes read so far against the floor and the cap.
[[nodiscard]] std::optional<fetch::TransportErrc> checked(State& s) {
  return s.check.on_progress(std::chrono::milliseconds{s.clock.elapsed()},
                             static_cast<std::uint64_t>(s.body.size()));
}

/// The reply finished: post its completion, once.
void on_finished(const std::shared_ptr<State>& s) {
  if (s->over) {
    return;
  }
  s->over = true;
  QNetworkReply& reply = *s->reply;
  if (reply.isOpen()) {
    s->body += reply.readAll();
    // The last read counts too (N1): a body that ends past the cap is not
    // delivered.
    if (not s->failure and
        checked(*s) == fetch::TransportErrc::body_too_large) {
      s->failure = fetch::TransportErrc::body_too_large;
    }
  }
  Completion completion = completion_of(reply, *s);
  s->disconnect();
  // Inside the reply's own signal: deleted when the loop next runs.
  s->reply.release()->deleteLater();
  QObject* receiver = s->receiver.data();
  if (receiver == nullptr) {
    return;
  }
  QMetaObject::invokeMethod(
      receiver,
      [weak = std::weak_ptr<State>{s},
       completion = std::move(completion)]() mutable {
        const auto state = weak.lock();
        if (not state or state->aborted or not state->done) {
          return;
        }
        auto done = std::move(state->done);
        done(std::move(completion));
      },
      Qt::QueuedConnection);
}

void on_ready_read(const std::shared_ptr<State>& s) {
  if (s->over) {
    return;
  }
  const QByteArray more = s->reply->readAll();
  s->body += more;
  if (const auto failure = checked(*s)) {
    s->failure = failure;
    s->reply->abort();  // finished follows at once: on_finished posts it
    return;
  }
  // Inside the reply's signal, on the receiver's thread; the completion
  // is queued after it, so this never follows done.
  if (s->received and not more.isEmpty()) {
    s->received(static_cast<std::uint64_t>(more.size()));
  }
}

void on_redirected(const std::shared_ptr<State>& s, const QUrl& target) {
  if (s->over) {
    return;
  }
  // Qt asks again with a GET and no body, except after a 307 or a 308. A form
  // that is lost makes it another question, and its answer would be taken for
  // the first one's.
  const bool keeps_its_form =
      not s->has_form or
      s->reply->operation() == QNetworkAccessManager::PostOperation;
  if (keeps_its_form and detail::same_origin(s->url, s->url.resolved(target))) {
    Q_EMIT s->reply->redirectAllowed();
    return;
  }
  s->failure = fetch::TransportErrc::redirect_refused;
  s->reply->abort();
}

class QnamExchange final : public ExchangeControl {
 public:
  explicit QnamExchange(std::shared_ptr<State> state)
      : state_{std::move(state)} {}
  QnamExchange(const QnamExchange&) = delete;
  QnamExchange& operator=(const QnamExchange&) = delete;
  QnamExchange(QnamExchange&&) = delete;
  QnamExchange& operator=(QnamExchange&&) = delete;
  ~QnamExchange() override = default;

  void abort() noexcept override {
    state_->aborted = true;
    state_->done = nullptr;
    state_->received = nullptr;
    if (state_->over) {
      return;
    }
    state_->over = true;
    state_->disconnect();
    if (state_->reply) {
      state_->reply->abort();
      // Deleted now: nothing of an aborted exchange waits for the loop.
      state_->reply.reset();
    }
  }

 private:
  std::shared_ptr<State> state_;
};

[[nodiscard]] QNetworkRequest network_request(
    const HttpRequest& request, const fetch::ExchangeLimits& limits) {
  QNetworkRequest q{request.url};
  q.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                 QNetworkRequest::UserVerifiedRedirectPolicy);
  q.setMaximumRedirectsAllowed(max_redirects);
  q.setTransferTimeout(
      std::chrono::duration_cast<std::chrono::milliseconds>(limits.inactivity));
  q.setDecompressedSafetyCheckThreshold(
      static_cast<qint64>(limits.max_body_bytes));
  q.setHeader(QNetworkRequest::UserAgentHeader, request.user_agent);
  if (request.api_key) {
    // The one place the key is revealed (§8).
    const std::string_view key = request.api_key->reveal();
    q.setRawHeader("X-Api-Key",
                   QByteArray{key.data(), static_cast<qsizetype>(key.size())});
  }
  if (request.if_none_match) {
    const std::string_view tag = request.if_none_match->view();
    q.setRawHeader("If-None-Match",
                   QByteArray{tag.data(), static_cast<qsizetype>(tag.size())});
  }
  if (request.form) {
    q.setHeader(QNetworkRequest::ContentTypeHeader,
                QStringLiteral("application/x-www-form-urlencoded"));
  }
  return q;
}

}  // namespace

QnamTransport::QnamTransport(fetch::ExchangeLimits limits)
    : limits_{limits},
      manager_{std::make_unique<QNetworkAccessManager>()},
      live_{std::make_shared<std::size_t>(0)} {}

QnamTransport::~QnamTransport() = default;

Exchange QnamTransport::open(HttpRequest request, QObject* receiver, Done done,
                             Received received) {
  auto state = std::make_shared<State>(State{
      .reply = nullptr,
      .url = request.url,
      .has_form = request.form.has_value(),
      .origin = request.origin,
      .receiver = receiver,
      .done = std::move(done),
      .received = std::move(received),
      .check = fetch::ThroughputCheck{limits_},
      .clock = {},
      .body = {},
      .failure = std::nullopt,
      .connections = {},
  });
  state->clock.start();
  const QNetworkRequest asked = network_request(request, limits_);
  QNetworkReply* reply = request.form ? manager_->post(asked, *request.form)
                                      : manager_->get(asked);
  // The exchange owns the reply alone (B23): not the manager's child.
  reply->setParent(nullptr);
  ++*live_;
  QObject::connect(reply, &QObject::destroyed, [live = live_] { --*live; });
  state->reply.reset(reply);
  const std::weak_ptr<State> weak = state;
  state->connections = {
      QObject::connect(reply, &QNetworkReply::finished, reply,
                       [weak] {
                         if (auto s = weak.lock()) {
                           on_finished(s);
                         }
                       }),
      QObject::connect(reply, &QNetworkReply::readyRead, reply,
                       [weak] {
                         if (auto s = weak.lock()) {
                           on_ready_read(s);
                         }
                       }),
      QObject::connect(reply, &QNetworkReply::redirected, reply,
                       [weak](const QUrl& target) {
                         if (auto s = weak.lock()) {
                           on_redirected(s, target);
                         }
                       })};
  return Exchange{std::make_unique<QnamExchange>(std::move(state))};
}

std::size_t QnamTransport::live_replies() const noexcept { return *live_; }

const QObject& QnamTransport::manager() const noexcept { return *manager_; }

}  // namespace mov::providers
