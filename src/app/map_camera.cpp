// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_camera.hpp"

#include <QObject>
#include <optional>

#include "mov/app/timer.hpp"
#include "mov/app/view_box.hpp"
#include "mov/view/camera_view.hpp"

namespace mov::app {

MapCamera::MapCamera(TimerSource& timers, QObject* parent)
    : QObject{parent}, settle_timer_{timers.make_timer([this] { settle(); })} {}

MapCamera::~MapCamera() = default;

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

void MapCamera::settle() {
  settled_ = current_;
  Q_EMIT settled();
}

}  // namespace mov::app
