// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>

#include "mov/app/tile_cache_clearer.hpp"

namespace mov::ui {

/// The tile cache's database as the MapLibre plugin names it in its
/// `maplibre.cache.directory` (qt_mapping_engine.cpp: "<dir>/maplibre.db").
[[nodiscard]] QString maplibre_cache_database(const QString& directory);

/// app::TileCacheClearer over MapLibre (decision 103):
/// QMapLibre::movClearAmbientCache, which the overlay port adds to
/// QMapLibre::Core, empties the ambient cache of the database file source
/// the running map uses (the same path and size give the same source).
/// MapLibre answers on its database thread; the answer is posted back to
/// this object's thread (a QObject for its QPointer), and dropped if
/// this object is gone by then. With no cache directory (no map has made
/// one) there is nothing to clear: the answer is success, also posted.
class MapLibreTileCacheClearer final : public QObject,
                                       public app::TileCacheClearer {
 public:
  explicit MapLibreTileCacheClearer(QObject* parent = nullptr);
  MapLibreTileCacheClearer(const MapLibreTileCacheClearer&) = delete;
  MapLibreTileCacheClearer& operator=(const MapLibreTileCacheClearer&) = delete;
  MapLibreTileCacheClearer(MapLibreTileCacheClearer&&) = delete;
  MapLibreTileCacheClearer& operator=(MapLibreTileCacheClearer&&) = delete;
  ~MapLibreTileCacheClearer() override;

  void clear(const app::TileCacheLocation& cache, Done done) override;
};

}  // namespace mov::ui
