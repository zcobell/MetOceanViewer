// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_scale.hpp"

#include <QObject>
#include <QString>
#include <optional>

#include "mov/app/display_setting.hpp"
#include "mov/core/units.hpp"
#include "mov/view/scale_bar.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::app {

MapScale::MapScale(const DisplaySetting& display, QObject* parent)
    : QObject{parent}, display_{&display} {
  QObject::connect(display_, &DisplaySetting::unitsChanged, this,
                   &MapScale::update);
}

MapScale::~MapScale() = default;

void MapScale::measure(double spanMeters, double widthPx) {
  const auto room = view::Pixels::make(widthPx);
  measured_ =
      room ? std::optional{Measured{
                 .span = core::Length::in(spanMeters, core::LengthUnit::meter),
                 .room = *room}}
           : std::nullopt;
  update();
}

double MapScale::barWidth() const noexcept {
  return bar_ ? bar_->length.value() : 0.0;
}

QString MapScale::label() const {
  return bar_ ? QString::fromStdString(view::label(*bar_)) : QString{};
}

void MapScale::update() {
  const std::optional<view::ScaleBar> bar =
      measured_
          ? view::scale_bar(measured_->span, measured_->room, display_->units())
          : std::nullopt;
  if (bar == bar_) {
    return;
  }
  bar_ = bar;
  Q_EMIT changed();
}

}  // namespace mov::app
