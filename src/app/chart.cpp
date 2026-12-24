// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart.hpp"

#include "mov/app/chart_surface.hpp"

namespace mov::app {

Chart::Chart(const Clock& clock, TimerSource& timers, QObject* parent)
    : QObject{parent},
      clock_{&clock},
      panel_{std::make_unique<ChartSurface>(*this, timers,
                                            ChartSurface::max_panel_panes)},
      expanded_{std::make_unique<ChartSurface>(*this, timers, std::nullopt)} {}
Chart::~Chart() = default;
void Chart::set_content(ChartContent c, const ContentPolicy&) {
  content_ = std::move(c);
  if (content_.span()) {
    viewport_ = view::Viewport::make(*content_.span(), {});
  }
}
std::optional<ChartState> Chart::state() const { return {}; }
void Chart::setVisible(int, bool) {}
void Chart::zoomAt(double, double) {}
void Chart::panBy(double) {}
void Chart::panToStart() {}
void Chart::panToEnd() {}
void Chart::resetZoom() {}
void Chart::bring_into_window(core::Time) {}
void Chart::describeNow() {}

}  // namespace mov::app
