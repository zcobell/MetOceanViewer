// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of app's types (docs/gui-design.md §3.2). app's headers carry
// no QML macros, so app and its tests build against Qt Core alone; these
// foreign declarations, compiled into the MetOceanViewer module, register
// them. The type registrar finds the types in mov_app's metatypes
// (qt_extract_metatypes in src/app/CMakeLists.txt).

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/app/app_state.hpp"
#include "mov/app/geo_point.hpp"

namespace mov::ui::qml {

/// The root window's required property (`required property AppState
/// appState`), made by the composition (mov/ui/application.hpp).
struct AppStateForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::AppState)
  QML_NAMED_ELEMENT(AppState)
  QML_UNCREATABLE("Created by the composition")
};

/// A position QML hands to the app: `({lat: c.latitude, lon: c.longitude})`.
struct GeoPointForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::GeoPoint)
  QML_VALUE_TYPE(geoPoint)
  QML_STRUCTURED_VALUE
};

}  // namespace mov::ui::qml
