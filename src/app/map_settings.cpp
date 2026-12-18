// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_settings.hpp"

#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <optional>
#include <string_view>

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

MapSettings::MapSettings(SettingsStore& settings, const Appearance& appearance,
                         const std::filesystem::path& cache_dir,
                         QObject* parent)
    : QObject{parent},
      settings_{&settings},
      appearance_{&appearance},
      shown_{resolve(settings, appearance)},
      tile_cache_dir_{qt_path(cache_dir / "maplibre")},
      tile_cache_size_{QString::number(view::tile_cache_bytes(
          settings.current().preferences.tile_cache_mib))},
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

// A property's READ is a member function, though it reads only the table.
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
QStringList MapSettings::styleUrls() const {
  QStringList urls;
  for (const view::BasemapInfo& row : view::basemap_table) {
    urls.push_back(to_qstring(row.style_url));
  }
  return urls;
}

int MapSettings::basemap() const noexcept {
  return static_cast<int>(view::map_type_index(shown_));
}

QString MapSettings::attribution() const {
  return to_qstring(view::info(shown_).attribution);
}

void MapSettings::on_inputs_changed() {
  const view::Basemap shown = resolve(*settings_, *appearance_);
  if (shown == shown_) {
    return;
  }
  shown_ = shown;
  Q_EMIT basemapChanged();
}

}  // namespace mov::app
