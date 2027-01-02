// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/mapbox_probe.hpp"

#include <QByteArray>
#include <QList>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/providers/user_agent.hpp"
#include "mov/view/basemap.hpp"

namespace mov::ui {

namespace {

/// The light Mapbox style's path in the Styles API: "mapbox://styles/<p>"
/// is "/styles/v1/<p>", as MapLibre's Mapbox configuration resolves it.
[[nodiscard]] QString style_path() {
  constexpr std::string_view scheme = "mapbox://styles/";
  constexpr std::string_view style =
      view::info(view::Basemap::mapbox).light_style;
  static_assert(style.starts_with(scheme));
  const std::string_view rest = style.substr(scheme.size());
  return QStringLiteral("/styles/v1/") + app::to_qstring(rest);
}

/// The object name of a reply's Check, which cancel() finds.
constexpr const char* check_name = "movMapboxCheck";

/// One check: decides on the reply's headers, or its first bytes for a
/// refusal, then aborts it. A child of the reply: destroyed with it, it
/// never answers.
class Check final : public QObject {
 public:
  Check(QNetworkReply& reply, std::chrono::milliseconds deadline,
        app::MapboxTokenCheck::Done done)
      : QObject{&reply}, reply_{&reply}, done_{std::move(done)} {
    setObjectName(QString::fromLatin1(check_name));
    QObject::connect(&listening_, &QTimer::timeout, this, [this] {
      if (++parts_listened_ == deadline_parts) {
        on_body(true);
      }
    });
    listening_.start(deadline / deadline_parts);
    QObject::connect(reply_, &QNetworkReply::metaDataChanged, this,
                     [this] { on_headers(); });
    QObject::connect(reply_, &QNetworkReply::readyRead, this,
                     [this] { on_body(false); });
    QObject::connect(reply_, &QNetworkReply::finished, this,
                     [this] { on_body(true); });
  }

 private:
  [[nodiscard]] std::optional<int> status() const {
    const QVariant status =
        reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    return status.isValid() ? std::optional{status.toInt()} : std::nullopt;
  }

  [[nodiscard]] bool refused() const {
    constexpr int unauthorized = 401;
    constexpr int forbidden = 403;
    const std::optional<int> code = status();
    return code == unauthorized or code == forbidden;
  }

  void on_headers() {
    if (status() and not refused()) {
      finish(app::mapbox_verdict({.status = status(), .mapbox_error = false}));
    }
  }

  /// A refusal's body, once it is all here, the limit is reached or the
  /// deadline is past; or the end of a reply that had no status.
  void on_body(bool ended) {
    if (not refused()) {
      if (ended) {
        finish(
            app::mapbox_verdict({.status = status(), .mapbox_error = false}));
      }
      return;
    }
    body_ += reply_->read(app::mapbox_error_body_limit + 1 - body_.size());
    if (not ended and body_.size() <= app::mapbox_error_body_limit) {
      return;
    }
    finish(app::mapbox_verdict(
        {.status = status(),
         .mapbox_error = app::mapbox_error_body(
             reply_->rawHeader(QByteArrayLiteral("Content-Type")), body_)}));
  }

  void finish(app::MapboxVerdict verdict) {
    // Nothing more from this reply nor the deadline; `done` last, as it may
    // destroy the probe, and with it the reply and this.
    listening_.stop();
    QObject::disconnect(reply_, nullptr, this, nullptr);
    const app::MapboxTokenCheck::Done done = std::move(done_);
    QNetworkReply* const reply = reply_;
    reply->abort();
    reply->deleteLater();
    done(verdict);
  }

  QNetworkReply* reply_;
  app::MapboxTokenCheck::Done done_;
  QByteArray body_;
  /// The deadline in parts, each counted when its timeout is heard: however
  /// long this thread stands still, as it does while the map is made at the
  /// start, that costs one part. Meanwhile no answer is heard either, and over
  /// TLS the request is not even sent.
  static constexpr int deadline_parts = 10;
  int parts_listened_ = 0;
  QTimer listening_;
};

}  // namespace

QUrl mapbox_api_base() {
  return QUrl{QStringLiteral("https://api.mapbox.com")};
}

QUrl mapbox_check_url(const QUrl& base, const app::MapboxToken& token) {
  QUrl url = base;
  url.setPath(style_path());
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("access_token"),
                     app::to_qstring(token.reveal()));
  url.setQuery(query);
  return url;
}

MapboxProbe::MapboxProbe(QUrl base, std::chrono::milliseconds check_deadline,
                         QObject* parent)
    : QObject{parent},
      base_{std::move(base)},
      deadline_{check_deadline},
      network_{std::make_unique<QNetworkAccessManager>()} {}

MapboxProbe::~MapboxProbe() { cancel(); }

void MapboxProbe::check(const app::MapboxToken& token, Done done) {
  QNetworkRequest request{mapbox_check_url(base_, token)};
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    providers::default_user_agent());
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  // The manager owns the reply; the check is the reply's child, so it goes
  // with it.
  QNetworkReply* const reply = network_->get(request);
  reply->setReadBufferSize(app::mapbox_error_body_limit);
  // Plan §7's "no new" allows a QObject made with its parent.
  new Check{*reply, deadline_, std::move(done)};
}

void MapboxProbe::cancel() noexcept {
  const QList<QNetworkReply*> replies =
      network_->findChildren<QNetworkReply*>(Qt::FindDirectChildrenOnly);
  for (QNetworkReply* const reply : replies) {
    // Its check first: the abort's finished() reaches no one.
    // Its parent, the reply, would delete it only later.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    delete reply->findChild<QObject*>(QString::fromLatin1(check_name),
                                      Qt::FindDirectChildrenOnly);
    reply->abort();
    reply->deleteLater();
  }
}

void OfflineMapboxTokenCheck::check(const app::MapboxToken& /*token*/,
                                    Done done) {
  // Answered later, as a real check is.
  QMetaObject::invokeMethod(
      this,
      [this, generation = generation_, done = std::move(done)] {
        if (generation == generation_) {
          done(app::MapboxVerdict::unverified);
        }
      },
      Qt::QueuedConnection);
}

void OfflineMapboxTokenCheck::cancel() noexcept { ++generation_; }

std::unique_ptr<app::MapboxTokenCheck> make_mapbox_check(
    const MapboxCheckChoice& choice) {
  return std::visit(
      core::Overloaded{
          [](const MapboxApi& api) -> std::unique_ptr<app::MapboxTokenCheck> {
            return std::make_unique<MapboxProbe>(api.base, api.deadline);
          },
          [](const NoMapboxCheck&) -> std::unique_ptr<app::MapboxTokenCheck> {
            return std::make_unique<OfflineMapboxTokenCheck>();
          }},
      choice);
}

}  // namespace mov::ui
