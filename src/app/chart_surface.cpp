// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_surface.hpp"

#include "mov/app/chart.hpp"

namespace mov::app {

ChartSurface::ChartSurface(Chart& c, TimerSource&, std::optional<std::size_t> m)
    : chart_{&c}, max_panes_{m} {}
ChartSurface::~ChartSurface() = default;
void ChartSurface::setActive(bool a) { active_ = a; }
void ChartSurface::setGeometry(const SurfaceGeometry&) {}
void ChartSurface::setHover(double) {}
void ChartSurface::clearHover() {}
void ChartSurface::stepCursor(int) {}
void ChartSurface::stepCursorByTick(int) {}
void ChartSurface::clearCursor() {}
QList<QList<QPointF>> ChartSurface::lines(int) const { return {}; }
QList<QPointF> ChartSurface::markers(int) const { return {}; }
QList<QList<QPointF>> ChartSurface::overviewLines(int) const { return {}; }
QList<QPointF> ChartSurface::overviewMarkers(int) const { return {}; }
QString ChartSurface::zoneText() const { return {}; }
QStringList ChartSurface::omittedPanes() const { return {}; }
SurfaceCosts ChartSurface::take_costs() noexcept { return {}; }

}  // namespace mov::app
