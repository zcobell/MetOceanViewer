// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Added to QMapLibre::Core by MetOceanViewer's overlay port (portfile.cmake):
// QMapLibre exports no part of MapLibre's storage API, and the map's cache
// database is reachable only from inside the library that owns its
// FileSourceManager.

#pragma once

#include <QtCore/QString>
#include <functional>
#include <memory>

#include "export_core.hpp"
#include "settings.hpp"

namespace QMapLibre {

/// Empties the ambient cache (every stored tile and resource outside an
/// offline region) of the database `settings` name, through
/// mbgl::DatabaseFileSource::clearAmbientCache: the file source a map made
/// with `settings` uses, open or not. `done` is called once, on MapLibre's
/// database thread, with an empty string on success or the reason it
/// failed, and with the file source: the caller drops that last reference
/// on its own thread (dropped on the database thread, it would join
/// itself).
Q_MAPLIBRE_CORE_EXPORT void movClearAmbientCache(
    const Settings &settings,
    std::function<void(QString, std::shared_ptr<void>)> done);

}  // namespace QMapLibre
