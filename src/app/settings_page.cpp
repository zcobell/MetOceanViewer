// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_page.hpp"

#include <QFuture>
#include <QString>
#include <QStringList>
#include <QtCore/QtLogging>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/providers/take_finished.hpp"
#include "mov/view/basemap.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A size as a picker shows it: "64 MiB", "1 GiB", "1.5 GiB".
[[nodiscard]] QString size_name(view::TileCacheMiB size) {
  constexpr std::int32_t mib_per_gib = 1024;
  constexpr std::int32_t half_gib = 512;
  const std::int32_t mib = size.mib();
  if (mib >= mib_per_gib and mib % half_gib == 0) {
    return QStringLiteral("%1 GiB").arg(static_cast<double>(mib) / mib_per_gib);
  }
  return QStringLiteral("%1 MiB").arg(mib);
}

/// `row` of a menu of `size` rows, or nullopt (logged) when it is none.
[[nodiscard]] std::optional<std::size_t> checked_row(int row, std::size_t size,
                                                     const char* what) {
  if (row < 0 or std::cmp_greater_equal(row, size)) {
    qWarning("settings: no such %s row (%d); nothing changed", what, row);
    return std::nullopt;
  }
  return static_cast<std::size_t>(row);
}

[[nodiscard]] int qml_index_of(const std::optional<std::size_t>& row) {
  return row ? static_cast<int>(*row) : -1;
}

/// `menu` with `zone` in it, after the system zone when missing.
[[nodiscard]] std::vector<view::DisplayZone> with_zone(
    std::vector<view::DisplayZone> menu, const view::DisplayZone& zone) {
  if (not view::zone_row(menu, zone)) {
    menu.insert(std::next(menu.begin()), zone);
  }
  return menu;
}

}  // namespace

SettingsPage::SettingsPage(SettingsStore& settings, MapSettings& map,
                           const ZoneSource& zones, TileCacheClearer& clearer,
                           QObject* parent)
    : QObject{parent},
      settings_{&settings},
      map_{&map},
      zones_{&zones},
      clearer_{&clearer},
      zone_menu_{with_zone({view::SystemZone{}}, preferences().display.zone)} {
  connect(settings_, &SettingsStore::changed, this,
          &SettingsPage::on_settings_changed);
  zones_->zone_menu().then(
      this, [this](QFuture<std::vector<view::DisplayZone>> menu) {
        install_zones(providers::take_finished(menu));
      });
}

SettingsPage::~SettingsPage() = default;

const view::Preferences& SettingsPage::preferences() const {
  return settings_->current().preferences;
}

void SettingsPage::install_zones(std::vector<view::DisplayZone> zones) {
  if (zones.empty()) {
    qWarning("settings: the zone list was not built; the system's zone only");
    zones.emplace_back(view::SystemZone{});
  }
  zone_menu_ = with_zone(std::move(zones), preferences().display.zone);
  Q_EMIT zonesChanged();
  Q_EMIT changed();  // the stored zone's row moved
}

void SettingsPage::on_settings_changed() {
  const view::DisplayZone& zone = preferences().display.zone;
  if (not view::zone_row(zone_menu_, zone)) {
    zone_menu_ = with_zone(std::move(zone_menu_), zone);
    Q_EMIT zonesChanged();
  }
  Q_EMIT changed();
}

QStringList SettingsPage::unitNames() {
  QStringList names;
  for (const view::UnitSystemRow& row : view::unit_system_menu) {
    names.push_back(to_qstring(row.label));
  }
  return names;
}

int SettingsPage::unitIndex() const {
  return static_cast<int>(view::unit_row(preferences().display.units));
}

QStringList SettingsPage::zoneNames() const {
  const std::string system_id = zones_->system_zone_id();
  QStringList names;
  names.reserve(static_cast<qsizetype>(zone_menu_.size()));
  for (const view::DisplayZone& zone : zone_menu_) {
    names.push_back(QString::fromStdString(view::zone_label(zone, system_id)));
  }
  return names;
}

int SettingsPage::zoneIndex() const {
  return qml_index_of(view::zone_row(zone_menu_, preferences().display.zone));
}

QStringList SettingsPage::basemapNames() {
  QStringList names{QStringLiteral("Follow the theme")};
  for (const view::BasemapInfo& row : view::basemap_table) {
    names.push_back(to_qstring(row.name));
  }
  return names;
}

int SettingsPage::basemapIndex() const {
  const auto& chosen = preferences().basemap;
  return chosen ? static_cast<int>(std::to_underlying(*chosen)) + 1 : 0;
}

QStringList SettingsPage::tileCacheNames() const {
  QStringList names;
  for (const view::TileCacheMiB size :
       view::tile_cache_menu(preferences().tile_cache)) {
    names.push_back(size_name(size));
  }
  return names;
}

int SettingsPage::tileCacheIndex() const {
  const auto menu = view::tile_cache_menu(preferences().tile_cache);
  const auto at = std::ranges::find(menu, preferences().tile_cache);
  return static_cast<int>(std::distance(menu.begin(), at));
}

void SettingsPage::chooseUnits(int row) {
  const auto r = checked_row(row, view::unit_system_menu.size(), "units");
  if (not r) {
    return;
  }
  settings_->update(
      [units = view::unit_system_menu[*r].system](view::UserSettings& s) {
        s.preferences.display.units = units;
      });
}

void SettingsPage::chooseZone(int row) {
  const auto r = checked_row(row, zone_menu_.size(), "zone");
  if (not r) {
    return;
  }
  settings_->update([&zone = zone_menu_[*r]](view::UserSettings& s) {
    s.preferences.display.zone = zone;
  });
}

void SettingsPage::chooseBasemap(int row) {
  const auto r = checked_row(row, view::basemap_table.size() + 1, "basemap");
  if (not r) {
    return;
  }
  map_->choose(*r == 0 ? std::nullopt
                       : std::optional{view::basemap_table[*r - 1].basemap});
}

void SettingsPage::chooseTileCache(int row) {
  const auto menu = view::tile_cache_menu(preferences().tile_cache);
  const auto r = checked_row(row, menu.size(), "tile cache");
  if (not r) {
    return;
  }
  settings_->update([size = menu[*r]](view::UserSettings& s) {
    s.preferences.tile_cache = size;
  });
}

void SettingsPage::clearTileCache() {
  if (clear_ == TileCacheClear::Clearing) {
    return;
  }
  set_clear(TileCacheClear::Clearing);
  const TileCacheLocation cache{
      .directory = map_->tileCacheDirectory(),
      .bytes = static_cast<std::uint64_t>(preferences().tile_cache.bytes())};
  // The clearer outlives this page (AppStateServices), so `done` never
  // runs after it; a QPointer would not be needed either way.
  clearer_->clear(cache,
                  [this](std::expected<void, TileCacheClearFailure> outcome) {
                    if (not outcome) {
                      qWarning("map: the tile cache was not cleared (%s)",
                               qUtf8Printable(outcome.error().reason));
                      set_clear(TileCacheClear::Failed);
                      return;
                    }
                    qInfo("map: the tile cache was cleared, as Settings asked");
                    set_clear(TileCacheClear::Cleared);
                  });
}

void SettingsPage::set_clear(TileCacheClear state) {
  if (state != clear_) {
    clear_ = state;
    Q_EMIT tileCacheClearChanged();
  }
}

}  // namespace mov::app
