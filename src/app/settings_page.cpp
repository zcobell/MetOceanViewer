// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_page.hpp"

#include <QString>
#include <QStringList>
#include <QtCore/QtLogging>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/view/basemap.hpp"

namespace mov::app {

namespace {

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

}  // namespace

SettingsPage::SettingsPage(SettingsStore& settings, MapSettings& map,
                           TileCacheClearer& clearer, QObject* parent)
    : QObject{parent}, settings_{&settings}, map_{&map}, clearer_{&clearer} {
  connect(settings_, &SettingsStore::changed, this, &SettingsPage::changed);
}

SettingsPage::~SettingsPage() = default;

const view::Preferences& SettingsPage::preferences() const {
  return settings_->current().preferences;
}

QStringList SettingsPage::basemapNames() {
  return QStringList{QStringLiteral("Follow the theme")} +
         MapSettings::basemapNames();
}

int SettingsPage::basemapIndex() const {
  const auto chosen = preferences().basemap.basemap();
  return chosen ? static_cast<int>(view::style_row(*chosen)) + 1 : 0;
}

QStringList SettingsPage::tileCacheNames() const {
  return to_list(view::tile_cache_menu(preferences().tile_cache) |
                 std::views::transform(size_name));
}

int SettingsPage::tileCacheIndex() const {
  const auto menu = view::tile_cache_menu(preferences().tile_cache);
  const auto at = std::ranges::find(menu, preferences().tile_cache);
  return static_cast<int>(std::distance(menu.begin(), at));
}

int SettingsPage::pairingTolerance() const {
  return preferences().pairing_tolerance.meters();
}

void SettingsPage::setPairingTolerance(int meters) {
  const auto tolerance = view::PairingTolerance::make(meters);
  if (not tolerance) {
    qWarning("settings: no tolerance of %d m; nothing changed", meters);
    return;
  }
  settings_->update([to = *tolerance](view::UserSettings& s) {
    s.preferences.pairing_tolerance = to;
  });
}

void SettingsPage::chooseBasemap(int row) {
  const auto r = checked_row(row, view::map_styles.size() + 1, "basemap");
  if (not r) {
    return;
  }
  map_->chooseIndex(static_cast<int>(*r) - 1);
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
