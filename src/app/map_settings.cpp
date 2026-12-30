// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_settings.hpp"

#include <QFileInfo>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ranges>

#include "mov/app/appearance.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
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

/// `path` as Qt writes paths ('/' separators), as the plugin appends to it.
[[nodiscard]] QString qt_path(const std::filesystem::path& path) {
  return QFileInfo{path}.filePath();
}

[[nodiscard]] view::Basemap resolve(const SettingsStore& settings,
                                    const Appearance& appearance,
                                    const MapboxSetting& mapbox) {
  return view::resolve_basemap(
      {.chosen = settings.current().preferences.basemap.basemap(),
       .dark = appearance.dark(),
       .access_token_usable = mapbox.usable().has_value()});
}

/// The map cannot use the token, known from a settled state: none, refused,
/// unreadable, unreachable, or (Unknown once the read ends) the keychain
/// did not answer in time. A Save under way leaves the state as it was, so
/// the toast stays until its verdict.
[[nodiscard]] bool token_unusable(const MapboxSetting& mapbox) {
  switch (mapbox.state()) {
    case MapboxSetting::State::Unknown:
      return not mapbox.busy();
    case MapboxSetting::State::Absent:
    case MapboxSetting::State::Unreachable:
    case MapboxSetting::State::Rejected:
    case MapboxSetting::State::Unusable:
    case MapboxSetting::State::Failed:
    case MapboxSetting::State::NotRemoved:
      return true;
    case MapboxSetting::State::Checking:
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
    case MapboxSetting::State::Unreachable:
      return QStringLiteral(
          "Mapbox cannot be reached. The map shows OpenFreeMap, and Mapbox "
          "again once it answers.");
    case MapboxSetting::State::Rejected:
      return QStringLiteral(
          "Mapbox refused your access token. Enter a new one in Settings › "
          "Map; until then the map shows OpenFreeMap.");
    case MapboxSetting::State::Unusable:
      return QStringLiteral(
          "The Mapbox access token kept is not a valid token. Enter a new "
          "one in Settings › Map; until then the map shows OpenFreeMap.");
    case MapboxSetting::State::NotRemoved:
      return QStringLiteral(
          "The map no longer uses your Mapbox access token, though the "
          "keychain kept it (see Settings › Map). Until you enter one, the "
          "map shows OpenFreeMap.");
    case MapboxSetting::State::Unknown:
    case MapboxSetting::State::Checking:
    case MapboxSetting::State::Accepted:
    case MapboxSetting::State::Unverified:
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

MapSettings::MapSettings(const MapSettingsServices& services,
                         const std::filesystem::path& cache_dir,
                         QObject* parent)
    : ToastSource{parent},
      settings_{&services.settings},
      appearance_{&services.appearance},
      mapbox_{&services.mapbox},
      toasts_{&services.toasts},
      shown_{resolve(services.settings, services.appearance, services.mapbox)},
      map_type_{static_cast<int>(
          view::map_type_index(shown_, services.appearance.dark()))},
      choice_{services.settings.current().preferences.basemap},
      mapbox_token_{mapboxToken()},
      tile_cache_dir_{qt_path(tile_cache_dir(cache_dir))},
      tile_cache_size_{QString::number(
          services.settings.current().preferences.tile_cache.bytes())},
      sprite_dir_{qt_path(cache_dir / "sprites")},
      settle_timer_{services.timers.make_timer([this] { settle_basemap(); })} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(appearance_, &Appearance::darkChanged, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(mapbox_, &MapboxSetting::usableChanged, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(mapbox_, &MapboxSetting::changed, this,
                   &MapSettings::follow_token);
  load_token();
  // A Mapbox pick whose token is being read: the map waits for it, briefly.
  if (needs_token() and mapbox_->busy()) {
    settled_ = false;
    settle_timer_->start(map_token_wait);
  }
  follow_token();
}

MapSettings::~MapSettings() = default;

void MapSettings::settle_basemap() {
  if (settled_) {
    return;
  }
  settled_ = true;
  settle_timer_->stop();
  Q_EMIT basemapSettledChanged();
}

void MapSettings::store(view::BasemapChoice choice) {
  const std::uint64_t before = generation_;
  settings_->update([choice](view::UserSettings& settings) {
    settings.preferences.basemap = choice;
  });
  // The reason was told for an earlier pick: its toast stays for its whole
  // time again, or comes back if it has gone.
  if (warned_ and generation_ == before and
      not toasts_->update(fallback_toast())) {
    toasts_->post(fallback_toast());
  }
}

void MapSettings::choose(std::optional<view::Basemap> basemap) {
  view::BasemapChoice choice = settings_->current().preferences.basemap;
  choice.choose(basemap);
  store(choice);
}

void MapSettings::chooseIndex(int index) {
  if (index == -1) {
    choose(std::nullopt);
  } else if (index >= 0 and
             static_cast<std::size_t>(index) < view::map_styles.size()) {
    view::BasemapChoice choice = settings_->current().preferences.basemap;
    choice.choose(view::map_styles[static_cast<std::size_t>(index)]);
    store(choice);
  }
}

void MapSettings::setSatelliteLabels(bool on) {
  view::BasemapChoice choice = settings_->current().preferences.basemap;
  choice.set_satellite_labels(on);
  store(choice);
}

QStringList MapSettings::basemapNames() {
  return to_list(view::map_styles |
                 std::views::transform([](const view::MapStyle& row) {
                   return to_qstring(row.name);
                 }));
}

QList<int> MapSettings::serviceRows() {
  return to_list(view::every_basemap |
                 std::views::filter(view::starts_service) |
                 std::views::transform([](view::Basemap basemap) {
                   return static_cast<int>(view::style_row(basemap));
                 }));
}

int MapSettings::satelliteRow() noexcept {
  return static_cast<int>(view::satellite_row);
}

int MapSettings::chosenIndex() const noexcept {
  const auto chosen = choice_.basemap();
  return chosen ? static_cast<int>(view::style_row(*chosen)) : -1;
}

bool MapSettings::satelliteLabels() const noexcept {
  return choice_.satellite_labels();
}

QStringList MapSettings::styleUrls(Service service) {
  const view::ServiceStyles styles =
      view::service_styles(static_cast<view::BasemapService>(service));
  return to_list(styles.list() | std::views::transform(to_qstring));
}

MapSettings::Service MapSettings::service() const noexcept {
  return static_cast<Service>(view::info(shown_).service);
}

bool MapSettings::imagery() const noexcept {
  return view::info(shown_).imagery;
}

int MapSettings::mapTypeIndex() const noexcept { return map_type_; }

QString MapSettings::attribution() const {
  const QStringList parts =
      to_list(view::info(shown_).attribution |
              std::views::transform([](const view::AttributionLink& link) {
                return to_qstring(link.text);
              }));
  return parts.join(QLatin1Char{' '});
}

QVariantList MapSettings::attributionLinks() const {
  return to_list(
      view::info(shown_).attribution |
      std::views::transform([](const view::AttributionLink& link) -> QVariant {
        return QVariantMap{{QStringLiteral("text"), to_qstring(link.text)},
                           {QStringLiteral("url"), to_qstring(link.url)}};
      }));
}

QString MapSettings::attributionLogoName() const {
  const std::optional<view::BasemapLogo> logo = view::info(shown_).logo;
  return logo ? to_qstring(logo->name) : QString{};
}

QString MapSettings::attributionLogo() const {
  const std::optional<view::BasemapLogo> logo = view::info(shown_).logo;
  return logo ? QStringLiteral("images/") + to_qstring(logo->file) : QString{};
}

bool MapSettings::fallback() const noexcept {
  const auto chosen = choice_.basemap();
  return chosen and *chosen != shown_;
}

QString MapSettings::mapboxToken() const {
  const auto& token = mapbox_->usable();
  if (view::info(shown_).service != view::BasemapService::mapbox or not token) {
    return {};
  }
  return to_qstring(token->reveal());
}

void MapSettings::act(ActionId id, RequestGeneration generation) {
  if (not warned_ or generation != RequestGeneration{generation_}) {
    return;
  }
  if (id == use_openfreemap_action) {
    followTheme();
  } else if (id == open_settings_action) {
    Q_EMIT settingsRequested();
  }
}

void MapSettings::followTheme() { choose(std::nullopt); }

bool MapSettings::diskCache() const noexcept {
  return view::info(view::info(shown_).service).disk_cache;
}

bool MapSettings::needs_token() const noexcept {
  const auto chosen = choice_.basemap();
  return chosen and view::info(view::info(*chosen).service).needs_access_token;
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
  if (not mapbox_->busy() or
      mapbox_->state() != MapboxSetting::State::Unknown) {
    settle_basemap();
  }
  const std::optional<MapboxSetting::State> warn =
      needs_token() and token_unusable(*mapbox_)
          ? std::optional{mapbox_->state()}
          : std::nullopt;
  if (warn == warned_) {
    return;
  }
  // A new reason replaces the toast; none takes it back.
  if (warned_) {
    withdraw(RequestGeneration{generation_});
  }
  warned_ = warn;
  if (not warn) {
    return;
  }
  ++generation_;
  toasts_->post(fallback_toast());
}

Toast MapSettings::fallback_toast() {
  return Toast{.kind = Toast::Kind::warning,
               .message = {.title = QStringLiteral("The map shows OpenFreeMap"),
                           .body = why_not_shown(mapbox_->state()),
                           .details = {}},
               .origin = ToastOrigin{
                   .source = this,
                   .generation = RequestGeneration{generation_},
                   .actions = {{.label = QStringLiteral("Use OpenFreeMap"),
                                .id = use_openfreemap_action},
                               {.label = QStringLiteral("Open Settings"),
                                .id = open_settings_action}}}};
}

void MapSettings::on_inputs_changed() {
  const bool was_fallback = fallback();
  const bool needed_token = needs_token();
  const view::BasemapChoice choice = settings_->current().preferences.basemap;
  const bool choice_changed = choice.basemap() != choice_.basemap();
  const bool labels_changed =
      choice.satellite_labels() != choice_.satellite_labels();
  choice_ = choice;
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
  if (labels_changed) {
    Q_EMIT satelliteLabelsChanged();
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
    // Not for another basemap of the same service.
    if (not needed_token) {
      load_token();
    }
    follow_token();
  }
}

}  // namespace mov::app
