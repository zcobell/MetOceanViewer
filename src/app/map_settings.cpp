// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_settings.hpp"

#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string_view>

#include "mov/app/appearance.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

static_assert(
    static_cast<std::size_t>(MapSettings::Service::OpenFreeMap) ==
        static_cast<std::size_t>(view::BasemapService::openfreemap) and
    static_cast<std::size_t>(MapSettings::Service::Mapbox) ==
        static_cast<std::size_t>(view::BasemapService::mapbox) and
    view::every_basemap_service.size() == 2);

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// `path` as Qt writes paths ('/' separators), as the plugin appends to it.
[[nodiscard]] QString qt_path(const std::filesystem::path& path) {
  return QFileInfo{path}.filePath();
}

[[nodiscard]] view::Basemap resolve(const SettingsStore& settings,
                                    const Appearance& appearance,
                                    const MapboxSetting& mapbox) {
  return view::resolve_basemap(settings.current().preferences.basemap,
                               appearance.dark(), mapbox.usable().has_value());
}

/// The token is known to be of no use: none, refused, unreadable, or (still
/// Unknown once the read ends) the keychain did not answer in time.
[[nodiscard]] bool token_unusable(const MapboxSetting& mapbox) {
  switch (mapbox.state()) {
    case MapboxSetting::State::Unknown:
    case MapboxSetting::State::Absent:
    case MapboxSetting::State::Rejected:
    case MapboxSetting::State::Unusable:
    case MapboxSetting::State::Failed:
      return not mapbox.busy();
    case MapboxSetting::State::Accepted:
    case MapboxSetting::State::Unverified:
      break;
  }
  return false;
}

[[nodiscard]] QString why_not_shown(MapboxSetting::State state) {
  switch (state) {
    case MapboxSetting::State::Absent:
      return QStringLiteral(
          "Mapbox needs your access token. Enter it in Settings › Map; "
          "until then the map shows OpenFreeMap.");
    case MapboxSetting::State::Rejected:
      return QStringLiteral(
          "Mapbox refused your access token. Enter a new one in Settings › "
          "Map; until then the map shows OpenFreeMap.");
    case MapboxSetting::State::Unknown:
    case MapboxSetting::State::Accepted:
    case MapboxSetting::State::Unverified:
    case MapboxSetting::State::Unusable:
    case MapboxSetting::State::Failed:
      break;
  }
  return QStringLiteral(
      "Your Mapbox access token could not be read. See Settings › Map; "
      "until then the map shows OpenFreeMap.");
}

}  // namespace

std::filesystem::path tile_cache_dir(const std::filesystem::path& cache_dir) {
  return cache_dir / "maplibre";
}

MapSettings::MapSettings(SettingsStore& settings, const Appearance& appearance,
                         MapboxSetting& mapbox, NotificationListModel& toasts,
                         const std::filesystem::path& cache_dir,
                         QObject* parent)
    : ToastSource{parent},
      settings_{&settings},
      appearance_{&appearance},
      mapbox_{&mapbox},
      toasts_{&toasts},
      shown_{resolve(settings, appearance, mapbox)},
      map_type_{
          static_cast<int>(view::map_type_index(shown_, appearance.dark()))},
      chosen_{settings.current().preferences.basemap},
      mapbox_token_{mapboxToken()},
      tile_cache_dir_{qt_path(tile_cache_dir(cache_dir))},
      tile_cache_size_{
          QString::number(settings.current().preferences.tile_cache.bytes())},
      sprite_dir_{qt_path(cache_dir / "sprites")} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(appearance_, &Appearance::darkChanged, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(mapbox_, &MapboxSetting::usableChanged, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(mapbox_, &MapboxSetting::changed, this,
                   &MapSettings::follow_token);
  load_token();
  follow_token();
}

MapSettings::~MapSettings() = default;

void MapSettings::choose(std::optional<view::Basemap> basemap) {
  settings_->update([basemap](view::UserSettings& settings) {
    settings.preferences.basemap = basemap;
  });
}

void MapSettings::chooseIndex(int index) {
  if (index == -1) {
    choose(std::nullopt);
  } else if (index >= 0 and
             static_cast<std::size_t>(index) < view::basemap_table.size()) {
    choose(view::basemap_table[static_cast<std::size_t>(index)].basemap);
  }
}

QStringList MapSettings::basemapNames() {
  QStringList names;
  for (const view::BasemapInfo& row : view::basemap_table) {
    names.push_back(to_qstring(row.name));
  }
  return names;
}

int MapSettings::chosenIndex() const noexcept {
  return chosen_ ? static_cast<int>(*chosen_) : -1;
}

QStringList MapSettings::styleUrls(Service service) {
  const view::ServiceStyles styles =
      view::service_styles(static_cast<view::BasemapService>(service));
  QStringList urls;
  for (const std::string_view style : styles.list()) {
    urls.push_back(to_qstring(style));
  }
  return urls;
}

MapSettings::Service MapSettings::service() const noexcept {
  return static_cast<Service>(view::info(shown_).service);
}

int MapSettings::mapTypeIndex() const noexcept { return map_type_; }

QString MapSettings::attribution() const {
  QStringList parts;
  for (const view::AttributionLink& link : view::info(shown_).attribution) {
    parts.push_back(to_qstring(link.text));
  }
  return parts.join(QLatin1Char{' '});
}

QVariantList MapSettings::attributionLinks() const {
  QVariantList links;
  for (const view::AttributionLink& link : view::info(shown_).attribution) {
    links.push_back(QVariantMap{{QStringLiteral("text"), to_qstring(link.text)},
                                {QStringLiteral("url"), to_qstring(link.url)}});
  }
  return links;
}

QString MapSettings::attributionLogo() const {
  const std::optional<std::string_view> logo = view::info(shown_).logo;
  return logo ? QStringLiteral("images/") + to_qstring(*logo) : QString{};
}

bool MapSettings::fallback() const noexcept {
  return chosen_ and *chosen_ != shown_;
}

QString MapSettings::mapboxToken() const {
  const auto& token = mapbox_->usable();
  if (view::info(shown_).service != view::BasemapService::mapbox or not token) {
    return {};
  }
  return to_qstring(token->reveal());
}

void MapSettings::act(ActionId id, RequestGeneration generation) {
  if (id == use_openfreemap_action and warned_ and
      generation == RequestGeneration{generation_}) {
    choose(std::nullopt);
  }
}

bool MapSettings::needs_token() const noexcept {
  return chosen_ and view::info(view::info(*chosen_).service).needs_token;
}

void MapSettings::load_token() {
  // Once per choice: a read the keychain left unanswered is not retried
  // behind the user's back (the toast and the page say so; Save retries).
  if (needs_token() and mapbox_->state() == MapboxSetting::State::Unknown and
      not mapbox_->busy()) {
    mapbox_->load();
  }
}

void MapSettings::follow_token() {
  const bool warn = needs_token() and token_unusable(*mapbox_);
  if (warn == warned_) {
    return;
  }
  warned_ = warn;
  if (not warn) {
    withdraw(RequestGeneration{generation_});
    return;
  }
  ++generation_;
  toasts_->post(Toast{
      .kind = Toast::Kind::warning,
      .message = {.title = QStringLiteral("The map shows OpenFreeMap"),
                  .body = why_not_shown(mapbox_->state()),
                  .details = {}},
      .origin =
          ToastOrigin{.source = this,
                      .generation = RequestGeneration{generation_},
                      .actions = {{.label = QStringLiteral("Use OpenFreeMap"),
                                   .id = use_openfreemap_action}}}});
}

void MapSettings::on_inputs_changed() {
  const bool was_fallback = fallback();
  const std::optional<view::Basemap> chosen =
      settings_->current().preferences.basemap;
  const bool choice_changed = chosen != chosen_;
  chosen_ = chosen;
  const view::Basemap shown = resolve(*settings_, *appearance_, *mapbox_);
  // A theme change moves a basemap that follows it to its other style.
  const int map_type =
      static_cast<int>(view::map_type_index(shown, appearance_->dark()));
  const bool shown_changed = shown != shown_ or map_type != map_type_;
  shown_ = shown;
  map_type_ = map_type;
  const QString token = mapboxToken();
  const bool token_changed = token != mapbox_token_;
  mapbox_token_ = token;
  if (choice_changed) {
    Q_EMIT choiceChanged();
  }
  if (shown_changed) {
    Q_EMIT basemapChanged();
  }
  if (token_changed) {
    Q_EMIT mapboxTokenChanged();
  }
  if (fallback() != was_fallback) {
    Q_EMIT fallbackChanged();
  }
  if (choice_changed) {
    load_token();
    follow_token();
  }
}

}  // namespace mov::app
