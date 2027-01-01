// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_plot_surface.hpp"

#include <QList>
#include <QPointF>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/hwm.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app {

namespace {

/// How near a disc's center the pointer points at it, in pixels: a little more
/// than the largest disc.
constexpr double reach_px = 10.0;

}  // namespace

QList<HwmPlotDiscs> discs_of(const HwmPlotContent& content, double side) {
  const view::HwmDiscs places =
      view::hwm_discs(content.data->content.marks,
                      content.payload->categories(), content.axes, side);
  const auto in_pixels = [side](const view::PlotPlace& at) {
    return QPointF{at.across * side, (1.0 - at.up) * side};
  };
  return to_list(view::hwm_drawing_order |
                 std::views::transform([&](core::HwmCategory category) {
                   // None of them is dry.
                   const std::size_t index =
                       core::class_index(category).value_or(0);
                   return HwmPlotDiscs{
                       .hwm_class = HwmClass{category},
                       .centers = to_list(places.at(index) |
                                          std::views::transform(in_pixels))};
                 }));
}

HwmPlotSurface::~HwmPlotSurface() = default;

void HwmPlotSurface::show(std::optional<HwmPlotContent> content) {
  if (content != content_) {
    content_ = std::move(content);
    place_discs();
  }
}

std::optional<std::uint32_t> HwmPlotSurface::mark_at(double x, double y) const {
  if (not content_ or not(side_ > 0.0)) {
    return std::nullopt;
  }
  return view::nearest_mark(content_->data->content.marks, content_->axes,
                            {.across = x / side_, .up = 1.0 - (y / side_)},
                            reach_px / side_);
}

void HwmPlotSurface::setActive(bool active) {
  if (active_ != active) {
    active_ = active;
    place_discs();
    Q_EMIT activeChanged();
  }
}

void HwmPlotSurface::setSide(double side) {
  if (side_ != side) {
    side_ = side;
    place_discs();
    Q_EMIT sideChanged();
  }
}

void HwmPlotSurface::place_discs() {
  QList<HwmPlotDiscs> discs = active_ and content_ and side_ > 0.0
                                  ? discs_of(*content_, side_)
                                  : QList<HwmPlotDiscs>{};
  if (discs != discs_) {
    discs_ = std::move(discs);
    Q_EMIT discsChanged();
  }
}

}  // namespace mov::app
