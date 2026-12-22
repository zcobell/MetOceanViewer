// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/mapbox_probe.hpp"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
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
  return QStringLiteral("/styles/v1/") +
         QString::fromUtf8(rest.data(), static_cast<qsizetype>(rest.size()));
}

}  // namespace

QUrl mapbox_api_base() {
  return QUrl{QStringLiteral("https://api.mapbox.com")};
}

QUrl mapbox_check_url(const QUrl& base, const app::MapboxToken& token) {
  QUrl url = base;
  url.setPath(style_path());
  QUrlQuery query;
  const std::string_view text = token.reveal();
  query.addQueryItem(
      QStringLiteral("access_token"),
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
  url.setQuery(query);
  return url;
}

MapboxProbe::MapboxProbe(QUrl base, QObject* parent)
    : QObject{parent},
      base_{std::move(base)},
      network_{std::make_unique<QNetworkAccessManager>()} {}

MapboxProbe::~MapboxProbe() = default;

void MapboxProbe::check(const app::MapboxToken& token, Done done) {
  QNetworkRequest request{mapbox_check_url(base_, token)};
  request.setTransferTimeout(
      std::chrono::duration_cast<std::chrono::milliseconds>(timeout));
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    providers::default_user_agent());
  // The manager owns the reply, and deletes it with itself: a check in
  // flight when the probe goes is never answered.
  QNetworkReply* const reply = network_->get(request);
  QObject::connect(
      reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const QVariant status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        done(app::mapbox_verdict(
            status.isValid() ? std::optional{status.toInt()} : std::nullopt));
      });
}

}  // namespace mov::ui
