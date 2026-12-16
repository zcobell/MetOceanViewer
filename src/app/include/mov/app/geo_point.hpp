// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

namespace mov::app {

/// A position on the map as QML hands it over (docs/gui-design.md §3.2):
/// degrees north and east, as the map reports them, not yet validated. QML
/// writes one as `({lat: c.latitude, lon: c.longitude})`; a field the
/// object leaves out stays 0.0. The app converts it to a core::Location
/// where it needs one. Registered for QML by ui as
/// the value type `geoPoint` (src/ui/qml_types/app_types.hpp).
struct GeoPoint {
  Q_GADGET
  Q_PROPERTY(double lat MEMBER lat FINAL)
  Q_PROPERTY(double lon MEMBER lon FINAL)

 public:
  double lat = 0.0;
  double lon = 0.0;

  friend bool operator==(const GeoPoint&, const GeoPoint&) = default;
};

}  // namespace mov::app
