// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <chrono>
#include <cstdint>
#include <memory>
#include <variant>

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
/// of mapbox_check_url, decided on its headers (app::mapbox_verdict): 200
/// is accepted at once and the body is not read; a 401 or 403 is read up to
/// app::mapbox_error_body_limit bytes to see whether the refusal is
/// Mapbox's (app::mapbox_error_body); any other status is unverified. The
/// reply is then aborted. No redirect is followed and no request retried:
/// a 429 is not sent again on the user's account. A check has one deadline
/// for all of it (`deadline`), counted in parts while this thread turns its
/// event loop (app::MapboxTokenCheck::deadline): past it, a check without a
/// status is unreachable, like a network error, and a 403 without its whole
/// body is unverified.
///
/// It lives in ui beside the map, which sends the same token to the same
/// API, not in providers::Network (providers-design P1 records the
/// exception): the token travels only in this request's query, never in a
/// log, an error value or a cassette. The URL holds the token, so it is
/// never logged, nor is the reply's error text. cancel(), or the probe's
/// destruction, aborts every check under way, which then never answers.
class MapboxProbe final : public QObject, public app::MapboxTokenCheck {
 public:
  /// `base`: Mapbox's API; the tests' local server. `check_deadline`: a
  /// check's longest wait; the tests' shorter one.
  explicit MapboxProbe(QUrl base = mapbox_api_base(),
                       std::chrono::milliseconds check_deadline =
                           app::MapboxTokenCheck::deadline,
                       QObject* parent = nullptr);
  MapboxProbe(const MapboxProbe&) = delete;
  MapboxProbe& operator=(const MapboxProbe&) = delete;
  MapboxProbe(MapboxProbe&&) = delete;
  MapboxProbe& operator=(MapboxProbe&&) = delete;
  ~MapboxProbe() override;

  void check(const app::MapboxToken& token, Done done) override;
  void cancel() noexcept override;

 private:
  QUrl base_;
  std::chrono::milliseconds deadline_;
  /// Qt Network stays out of this header (mov_ui links it privately).
  std::unique_ptr<QNetworkAccessManager> network_;
};

/// A check that asks nobody: every token is unverified, so the map tries
/// it. The self-test's and the tests' (no network in ctest), chosen with
/// NoMapboxCheck.
class OfflineMapboxTokenCheck final : public QObject,
                                      public app::MapboxTokenCheck {
 public:
  using QObject::QObject;

  void check(const app::MapboxToken& token, Done done) override;
  void cancel() noexcept override;

 private:
  /// Counts cancel(): an answer queued before one is dropped.
  std::uint64_t generation_ = 0;
};

/// Mapbox's API at `base`, each check `deadline` at most (MapboxProbe): the
/// application's choice, and the startup tests' at a local server.
struct MapboxApi {
  QUrl base = mapbox_api_base();
  std::chrono::milliseconds deadline = app::MapboxTokenCheck::deadline;
};
/// No check (OfflineMapboxTokenCheck): the self-test's and the tests'.
struct NoMapboxCheck {};
/// How CompositionRoot checks the user's Mapbox token.
using MapboxCheckChoice = std::variant<MapboxApi, NoMapboxCheck>;

/// The check `choice` names.
[[nodiscard]] std::unique_ptr<app::MapboxTokenCheck> make_mapbox_check(
    const MapboxCheckChoice& choice);

}  // namespace mov::ui
