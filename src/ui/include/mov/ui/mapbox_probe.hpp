// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <memory>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"

class QNetworkAccessManager;

namespace mov::ui {

/// Mapbox's API, where `mapbox://` URLs go.
[[nodiscard]] QUrl mapbox_api_base();

/// What the check asks `base` for: the light Mapbox basemap's style
/// (view::basemap_table) from the Styles API, `/styles/v1/<owner>/<id>`,
/// with the token as `access_token`, as the map's first request is.
[[nodiscard]] QUrl mapbox_check_url(const QUrl& base,
                                    const app::MapboxToken& token);

/// app::MapboxTokenCheck over Qt Network (docs/gui-design.md §5.1): one GET
/// of mapbox_check_url, whose status alone is read (app::mapbox_verdict).
/// It lives in ui beside the map, which sends the same token to the same
/// API; the data providers' Network (fetch origins, gates, cassettes) has
/// no part in the map's requests. The URL holds the token, so it is never
/// logged. A reply has check()'s timeout as its transfer timeout; one still
/// in flight when the probe goes is aborted and never answered.
class MapboxProbe final : public QObject, public app::MapboxTokenCheck {
 public:
  /// `base`: Mapbox's API; the tests' local server.
  explicit MapboxProbe(QUrl base = mapbox_api_base(),
                       QObject* parent = nullptr);
  MapboxProbe(const MapboxProbe&) = delete;
  MapboxProbe& operator=(const MapboxProbe&) = delete;
  MapboxProbe(MapboxProbe&&) = delete;
  MapboxProbe& operator=(MapboxProbe&&) = delete;
  ~MapboxProbe() override;

  void check(const app::MapboxToken& token, Done done) override;

 private:
  QUrl base_;
  /// Qt Network stays out of this header (mov_ui links it privately).
  std::unique_ptr<QNetworkAccessManager> network_;
};

}  // namespace mov::ui
