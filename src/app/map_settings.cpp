// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_settings.hpp"

#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtCore/QtLogging>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>

#include "mov/app/appearance.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// `path` as Qt writes paths ('/' separators), as the plugin appends to it.
[[nodiscard]] QString qt_path(const std::filesystem::path& path) {
  return QFileInfo{path}.filePath();
}

[[nodiscard]] view::Basemap resolve(const SettingsStore& settings,
                                    const Appearance& appearance) {
  return view::resolve_basemap(settings.current().preferences.basemap,
                               appearance.dark());
}

}  // namespace

std::filesystem::path tile_cache_dir(const std::filesystem::path& cache_dir) {
  return cache_dir / "maplibre";
}

view::UserSettings clear_marked_tile_cache(
    view::UserSettings settings, const std::filesystem::path& cache_dir) {
  if (not settings.remembered.tile_cache_clear_pending) {
    return settings;
  }
  const std::filesystem::path dir = tile_cache_dir(cache_dir);
  std::error_code error;
  std::filesystem::remove_all(dir, error);
  if (error) {
    qWarning(
        "map: the tile cache %s was not cleared (%s); trying again at "
        "the next start",
        qUtf8Printable(qt_path(dir)), error.message().c_str());
    return settings;
  }
  qInfo("map: the tile cache was cleared, as Settings asked");
  settings.remembered.tile_cache_clear_pending = false;
  return settings;
}

MapSettings::MapSettings(SettingsStore& settings, const Appearance& appearance,
                         const std::filesystem::path& cache_dir,
                         QObject* parent)
    : QObject{parent},
      settings_{&settings},
      appearance_{&appearance},
      shown_{resolve(settings, appearance)},
      chosen_{settings.current().preferences.basemap},
      tile_cache_dir_{qt_path(tile_cache_dir(cache_dir))},
      tile_cache_size_{
          QString::number(settings.current().preferences.tile_cache.bytes())},
      sprite_dir_{qt_path(cache_dir / "sprites")} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &MapSettings::on_inputs_changed);
  QObject::connect(appearance_, &Appearance::darkChanged, this,
                   &MapSettings::on_inputs_changed);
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
  return chosen_ ? static_cast<int>(view::map_type_index(*chosen_)) : -1;
}

// A property's READ is a member function, though it reads only the table.
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
QStringList MapSettings::styleUrls() const {
  QStringList urls;
  for (const view::BasemapInfo& row : view::basemap_table) {
    urls.push_back(to_qstring(row.style_url));
  }
  return urls;
}

int MapSettings::mapTypeIndex() const noexcept {
  return static_cast<int>(view::map_type_index(shown_));
}

QString MapSettings::attribution() const {
  return to_qstring(view::info(shown_).attribution);
}

void MapSettings::on_inputs_changed() {
  const std::optional<view::Basemap> chosen =
      settings_->current().preferences.basemap;
  if (chosen != chosen_) {
    chosen_ = chosen;
    Q_EMIT choiceChanged();
  }
  const view::Basemap shown = resolve(*settings_, *appearance_);
  if (shown == shown_) {
    return;
  }
  shown_ = shown;
  Q_EMIT basemapChanged();
}

}  // namespace mov::app
