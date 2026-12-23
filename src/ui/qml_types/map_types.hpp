// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of the map glue's types (src/ui/map/, mov_ui_map), as
// app_types.hpp gives app's: foreign declarations compiled into the
// MetOceanViewer module, the types found in mov_ui_map's metatypes. The
// two object types are creatable: StationMapStyle.qml makes them. The two
// value types are StationStyle's rows: QML reads them, never builds one.

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/ui/map/glyph_sprite.hpp"
#include "mov/ui/map/station_style.hpp"

namespace mov::ui::qml {

/// The station layers' style expressions (`StationStyle.HoverRing`, ...).
struct StationStyleForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::StationStyle)
  QML_NAMED_ELEMENT(StationStyle)
};

/// A glyph sprite drawn and written for the style's ImageParameter.
struct GlyphSpriteForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::GlyphSprite)
  QML_NAMED_ELEMENT(GlyphSprite)
};

/// A catalog provider's map source (StationStyle.sources).
struct MapSourceForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::MapSource)
  QML_VALUE_TYPE(mapSource)
};

/// A catalog layer and its expressions (StationStyle.layersBottomUp).
struct MapLayerForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::MapLayer)
  QML_VALUE_TYPE(mapLayer)
};

}  // namespace mov::ui::qml
