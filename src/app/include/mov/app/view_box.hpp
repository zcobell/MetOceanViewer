// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <optional>

#include "mov/app/geo_point.hpp"
#include "mov/view/camera_view.hpp"

namespace mov::app {

/// What the map shows, as QML hands it over (docs/gui-design.md §3.2,
/// §5.4): the coordinates of its top-left and bottom-right pixels and its
/// size in pixels, not yet validated. QML writes one as
/// `({northWest: c(0, 0), southEast: c(width, height), widthPx: width,
/// heightPx: height})`, with `c` the map's toCoordinate as a GeoPoint.
/// Registered for QML by ui as the value type `viewBox`
/// (src/ui/qml_types/app_types.hpp).
struct ViewBox {
  Q_GADGET
  Q_PROPERTY(mov::app::GeoPoint northWest MEMBER north_west FINAL)
  Q_PROPERTY(mov::app::GeoPoint southEast MEMBER south_east FINAL)
  Q_PROPERTY(double widthPx MEMBER width_px FINAL)
  Q_PROPERTY(double heightPx MEMBER height_px FINAL)

 public:
  GeoPoint north_west;
  GeoPoint south_east;
  double width_px = 0.0;
  double height_px = 0.0;

  friend bool operator==(const ViewBox&, const ViewBox&) = default;
};

/// The box's corners and size, validated: nullopt when a corner is not a
/// position (a coordinate off the map is NaN) or a size is not finite or
/// is negative.
[[nodiscard]] std::optional<view::ViewCorners> corners_of(const ViewBox& box);

}  // namespace mov::app
