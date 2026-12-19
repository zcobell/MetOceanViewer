// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/maplibre_tile_cache.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QMapLibre/Settings>
#include <QMapLibre/mov_ambient_cache.hpp>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringLiteral>
#include <QtCore/QtLogging>
#include <algorithm>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <utility>

namespace mov::ui {

QString maplibre_cache_database(const QString& directory) {
  return directory + QStringLiteral("/maplibre.db");
}

MapLibreTileCacheClearer::MapLibreTileCacheClearer(QObject* parent)
    : QObject{parent} {}

MapLibreTileCacheClearer::~MapLibreTileCacheClearer() = default;

void MapLibreTileCacheClearer::clear(const app::TileCacheLocation& cache,
                                     Done done) {
  // No directory, no cache (the plugin makes it with the map): nothing to
  // clear, and SQLite could not open a database there. Answered as
  // MapLibre's answer is, later on this thread.
  if (not QDir{cache.directory}.exists()) {
    QMetaObject::invokeMethod(
        this, [done = std::move(done)] { done({}); }, Qt::QueuedConnection);
    return;
  }
  // As the plugin builds its settings from Main.qml's parameters: only the
  // cache's path and size differ from the defaults.
  QMapLibre::Settings settings;
  settings.setCacheDatabasePath(maplibre_cache_database(cache.directory));
  settings.setCacheDatabaseMaximumSize(
      static_cast<unsigned>(std::min<std::uint64_t>(
          cache.bytes, std::numeric_limits<unsigned>::max())));
  QMapLibre::movClearAmbientCache(
      settings, [self = QPointer{this}, done = std::move(done)](
                    const QString& reason, std::shared_ptr<void> source) {
        // MapLibre's database thread. The call is posted to the
        // application, which outlives every clearer, so `source`'s last
        // reference always goes on the GUI thread, never this one (where
        // it would join itself); `self` is read there too.
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, done, reason, source = std::move(source)] {
              if (self.isNull()) {
                return;
              }
              if (reason.isEmpty()) {
                done({});
              } else {
                done(std::unexpected{
                    app::TileCacheClearFailure{.reason = reason}});
              }
            },
            Qt::QueuedConnection);
      });
}

}  // namespace mov::ui
