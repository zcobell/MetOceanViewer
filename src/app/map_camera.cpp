// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_camera.hpp"

#include <QObject>
#include <QRectF>
#include <optional>

#include "mov/app/geo_point.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] GeoPoint point_of(core::Location location) noexcept {
  return GeoPoint{.lat = location.lat(), .lon = location.lon()};
}

[[nodiscard]] GeoPoint point_of(const view::CameraPosition& position) noexcept {
  return point_of(position.center());
}

[[nodiscard]] std::optional<core::Location> location_of(
    const GeoPoint& point) noexcept {
  const auto location =
      core::Location::make({.lat = point.lat, .lon = point.lon});
  return location ? std::optional{*location} : std::nullopt;
}

/// nullopt when `rect` has no inside: nothing of the map is free.
[[nodiscard]] std::optional<view::ScreenRect> screen_rect_of(
    const QRectF& rect) noexcept {
  const auto made = view::ScreenRect::make({.left = rect.left(),
                                            .top = rect.top(),
                                            .right = rect.right(),
                                            .bottom = rect.bottom()});
  return made ? std::optional{*made} : std::nullopt;
}

}  // namespace

MapCamera::MapCamera(TimerSource& timers, SettingsStore& settings,
                     QObject* parent)
    : QObject{parent},
      settings_{&settings},
      start_{settings.current().remembered.camera},
      home_{view::home_camera()},
      settle_timer_{timers.make_timer([this] { settle(); })} {}

// A move in the last settle_delay before quit has not settled: stored
// here. The settings outlive the camera, and the writer's shutdown, later,
// writes the final snapshot (app_services.hpp).
MapCamera::~MapCamera() { remember(); }

void MapCamera::setView(const ViewBox& box) {
  const auto corners = corners_of(box);
  if (not corners) {
    return;
  }
  const auto view = view::camera_view(*corners);
  if (not view or current_ == *view) {
    return;
  }
  current_ = *view;
  settle_timer_->start(settle_delay);
  Q_EMIT viewChanged();
}

void MapCamera::setPosition(const GeoPoint& center, double zoomLevel) {
  if (auto position = view::CameraPosition::make(
          {.lat = center.lat, .lon = center.lon}, zoomLevel);
      position and position_ != *position) {
    position_ = *position;
    settle_timer_->start(settle_delay);
  }
}

GeoPoint MapCamera::centerFor(const GeoPoint& station, const QRectF& freeMap,
                              double levelsIn) const {
  const auto at = location_of(station);
  if (not at or not current_) {
    return station;
  }
  const auto scale = current_->scale.zoomed_in(levelsIn);
  if (not scale) {
    return station;
  }
  return point_of(
      view::center_for(*at, screen_rect_of(freeMap), *current_, *scale));
}

GeoPoint MapCamera::nearestCenterFor(const GeoPoint& station,
                                     const QRectF& freeMap) const {
  const auto at = location_of(station);
  if (not at or not current_) {
    return openingCenter();
  }
  return point_of(
      view::nearest_center_for(*at, screen_rect_of(freeMap), *current_));
}

GeoPoint MapCamera::startCenter() const noexcept { return point_of(start_); }

void MapCamera::go_to(const view::CameraPosition& position) {
  position_ = position;
  Q_EMIT moveRequested(point_of(position), position.zoom_level());
}

GeoPoint MapCamera::openingCenter() const noexcept {
  return point_of(position());
}

double MapCamera::openingZoomLevel() const noexcept {
  return position().zoom_level();
}

GeoPoint MapCamera::homeCenter() const noexcept { return point_of(home_); }

void MapCamera::settle() {
  settled_ = current_;
  remember();
  Q_EMIT settled();
}

void MapCamera::remember() {
  if (position_ and settings_->remembers_look()) {
    settings_->update([position = *position_](view::UserSettings& settings) {
      settings.remembered.camera = position;
    });
  }
}

}  // namespace mov::app
