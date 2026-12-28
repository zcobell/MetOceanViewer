// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/fly_out_layout.hpp"

#include <QPointF>
#include <QRectF>
#include <cstddef>
#include <optional>

#include "mov/view/camera_view.hpp"
#include "mov/view/fly_out.hpp"

namespace mov::app {

FlyOutLayout::FlyOutLayout(int count, QPointF at, const QRectF& room) {
  const auto rect = view::ScreenRect::make({.left = room.left(),
                                            .top = room.top(),
                                            .right = room.right(),
                                            .bottom = room.bottom()});
  if (rect and count > 0) {
    layout_ = view::fly_out(static_cast<std::size_t>(count),
                            {.x = at.x(), .y = at.y()}, *rect);
  }
}

const view::FlyOutSpot* FlyOutLayout::spot(int index) const {
  return layout_ and index >= 0 and
                 static_cast<std::size_t>(index) < layout_->spots.size()
             ? &layout_->spots[static_cast<std::size_t>(index)]
             : nullptr;
}

QPointF FlyOutLayout::centerOf(int index) const {
  const view::FlyOutSpot* const found = spot(index);
  return found != nullptr ? QPointF{found->center.x, found->center.y}
                          : middle();
}

bool FlyOutLayout::isLeft(int index) const {
  const view::FlyOutSpot* const found = spot(index);
  return found != nullptr and found->side == view::LabelSide::left;
}

double FlyOutLayout::labelRoom(int index) const {
  if (not layout_) {
    return 0.0;
  }
  return isLeft(index) ? layout_->left_label : layout_->right_label;
}

QPointF FlyOutLayout::middle() const {
  return layout_ ? QPointF{layout_->middle.x, layout_->middle.y} : QPointF{};
}

double FlyOutLayout::reach() const { return layout_ ? layout_->reach : 0.0; }

double FlyOutLayout::discRadius() const {
  return layout_ ? layout_->disc_radius : 0.0;
}

bool FlyOutLayout::labelled() const { return layout_ and layout_->labelled; }

double FlyOutLayout::captionTop() const {
  return layout_ ? layout_->caption_top : 0.0;
}

}  // namespace mov::app
