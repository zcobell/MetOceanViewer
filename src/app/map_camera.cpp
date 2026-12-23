// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_camera.hpp"

#include <QObject>
#include <optional>

#include "mov/app/geo_point.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/view_box.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] GeoPoint point_of(const view::CameraPosition& position) noexcept {
  return GeoPoint{.lat = position.center().lat(),
                  .lon = position.center().lon()};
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
}

void MapCamera::setPosition(const GeoPoint& center, double zoomLevel) {
  if (auto position = view::CameraPosition::make(
          {.lat = center.lat, .lon = center.lon}, zoomLevel);
      position and position_ != *position) {
    position_ = *position;
    settle_timer_->start(settle_delay);
  }
}

GeoPoint MapCamera::startCenter() const noexcept { return point_of(start_); }

GeoPoint MapCamera::openingCenter() const noexcept {
  return point_of(position_.value_or(start_));
}

double MapCamera::openingZoomLevel() const noexcept {
  return position_.value_or(start_).zoom_level();
}

GeoPoint MapCamera::homeCenter() const noexcept { return point_of(home_); }

void MapCamera::settle() {
  settled_ = current_;
  remember();
  Q_EMIT settled();
}

void MapCamera::remember() {
  if (position_) {
    settings_->update([position = *position_](view::UserSettings& settings) {
      settings.remembered.camera = position;
    });
  }
}

}  // namespace mov::app
