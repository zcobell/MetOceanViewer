// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// See mov_ambient_cache.hpp. Compiled into QMapLibre::Core by the overlay
// port.

#include "mov_ambient_cache.hpp"

#include <exception>
#include <mbgl/storage/database_file_source.hpp>
#include <mbgl/storage/file_source_manager.hpp>
#include <mbgl/storage/resource_options.hpp>
#include <mbgl/util/client_options.hpp>
#include <memory>
#include <utility>

namespace QMapLibre {

namespace {

// As map.cpp's resourceOptionsFromSettings (internal there): the fields the
// FileSourceManager keys its sources on must match the map's.
mbgl::ResourceOptions resourceOptions(const Settings &settings) {
  mbgl::ResourceOptions options;
  options.withAssetPath(settings.assetPath().toStdString())
      .withCachePath(settings.cacheDatabasePath().toStdString())
      .withMaximumCacheSize(settings.cacheDatabaseMaximumSize());
  if (settings.customTileServerOptions()) {
    options.withApiKey(settings.apiKey().toStdString())
        .withTileServerOptions(settings.tileServerOptions());
  }
  return options;
}

std::shared_ptr<mbgl::DatabaseFileSource> databaseSource(
    const Settings &settings) {
  return std::static_pointer_cast<mbgl::DatabaseFileSource>(
      mbgl::FileSourceManager::get()->getFileSource(
          mbgl::FileSourceType::Database, resourceOptions(settings),
          mbgl::ClientOptions()));
}

QString reasonOf(const std::exception_ptr &error) {
  try {
    std::rethrow_exception(error);
  } catch (const std::exception &e) {
    return QString::fromUtf8(e.what());
  } catch (...) {
    return QStringLiteral("unknown error");
  }
}

}  // namespace

void movClearAmbientCache(
    const Settings &settings,
    std::function<void(QString, std::shared_ptr<void>)> done) {
  auto source = databaseSource(settings);
  if (!source) {
    done(QStringLiteral("MapLibre has no database file source"), nullptr);
    return;
  }
  auto *raw = source.get();
  raw->clearAmbientCache([done = std::move(done), source = std::move(source)](
                             const std::exception_ptr &error) mutable {
    done(error ? reasonOf(error) : QString{}, std::move(source));
  });
}

}  // namespace QMapLibre
