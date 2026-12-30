// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_plot_surface.hpp"

#include <QList>
#include <QPointF>
#include <array>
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

/// The middle classes first, then outwards: a large error is what one looks
/// for, and many small ones must not cover it.
constexpr std::array drawing_order{
    core::HwmCategory::bin3, core::HwmCategory::bin4, core::HwmCategory::bin2,
    core::HwmCategory::bin5, core::HwmCategory::bin1, core::HwmCategory::bin6,
    core::HwmCategory::bin0, core::HwmCategory::bin7};

/// How near a disc's center the pointer points at it, in pixels: a little more
/// than the largest disc.
constexpr double reach_px = 10.0;

}  // namespace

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
  QList<HwmPlotDiscs> discs;
  if (active_ and content_ and side_ > 0.0) {
    const view::HwmDiscs places =
        view::hwm_discs(content_->data->content.marks,
                        content_->payload->categories(), content_->axes, side_);
    const auto in_pixels = [this](const view::PlotPlace& at) {
      return QPointF{at.across * side_, (1.0 - at.up) * side_};
    };
    discs = to_list(
        drawing_order | std::views::transform([&](core::HwmCategory category) {
          // None of them is dry.
          const std::size_t index = core::class_index(category).value_or(0);
          return HwmPlotDiscs{
              .hwm_class = HwmClass{category},
              .centers =
                  to_list(places.at(index) | std::views::transform(in_pixels))};
        }));
  }
  if (discs != discs_) {
    discs_ = std::move(discs);
    Q_EMIT discsChanged();
  }
}

}  // namespace mov::app
