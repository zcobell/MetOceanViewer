// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QColor>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "chart_view_rig.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"

/// The expanded chart (ExpandedChart.qml) over a window with the panel's chart
/// and the button that opens it, for test_expanded_chart.cpp and
/// test_expanded_chart_pixels.cpp.
namespace mov::test::expanded_chart {

using namespace std::chrono_literals;

/// The window: its least size (Tokens.windowMinimumWidth and Height) or the
/// drawings'.
inline const QByteArray over_the_panel = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Rectangle {
    id: scene
    required property Chart chart
    property bool least: false
    width: scene.least ? Tokens.windowMinimumWidth : 1280
    height: scene.least ? Tokens.windowMinimumHeight : 800
    color: Tokens.surfaceSolid
    IconButton {
        id: opener
        objectName: "opener"
        glyph: Icons.open_in_full
        text: "Expand chart"
        onClicked: expanded.open()
    }
    ChartView {
        objectName: "panelView"
        y: 100
        width: 472
        chart: scene.chart
        surface: scene.chart.panel
        paused: expanded.visible
        Accessible.name: "Water level chart, Pensacola"
        Keys.onReturnPressed: expanded.open()
    }
    ExpandedChart {
        id: expanded
        objectName: "expandedChart"
        title: "Pensacola · Water level"
        subtitle: "NOAA CO-OPS 8729840 · m above MLLW"
        glyph: Icons.waves
        chart: scene.chart
        chartName: "Water level chart, Pensacola"
        focusFallback: fallback
    }
    Item {
        id: fallback
        objectName: "fallback"
    }
}
)";

enum class Window : bool { usual, least };

/// `count` compared gauges, in the first slots, named "Gauge A" and so on.
[[nodiscard]] inline app::ChartContent compared_gauges(std::size_t count) {
  std::vector<app::ChartSeries> members;
  for (std::size_t i = 0; i < count; ++i) {
    auto member =
        chart::chart_series(chart::gauge_specs()[chart::gauge::observed],
                            chart::station(std::to_string(8729840 + i)));
    const auto slot = must(view::CompareSlot::make(i));
    member.color = slot;
    member.label = QStringLiteral("Gauge ") + app::letter_of(slot);
    members.push_back(std::move(member));
  }
  return chart::content_of(std::move(members));
}

class ExpandedRig : public chart_view::ChartViewRig {
 public:
  /// The expanded chart is still closed, unlike with opened().
  explicit ExpandedRig(app::ChartContent content,
                       core::Time now = chart::t0 + 73h,
                       Window size = Window::usual)
      : ChartViewRig{std::move(content), now,
                     chart_view::Scene{
                         .source = size == Window::least
                                       ? QByteArray{over_the_panel}.replace(
                                             "least: false", "least: true")
                                       : over_the_panel,
                         .view = "expandedChartView",
                         .expanded = true}} {}

  /// Opens it as a program does.
  ExpandedRig& open() {
    open_popup(dialog());
    settle();
    return *this;
  }

  [[nodiscard]] QObject& dialog() {
    return *popup_named(harness(), "expandedChart");
  }
  [[nodiscard]] QQuickItem& panel() {
    return *item_named(harness(), "panelView");
  }
  /// The strip of the overview, in the window.
  [[nodiscard]] QRectF strip() {
    return in_window(*item_named(harness(), "overviewStrip"));
  }
  [[nodiscard]] QRectF band() {
    return in_window(*item_named(harness(), "brushBand"));
  }
  /// A place in the strip, at a share of its width.
  [[nodiscard]] QPointF on_strip(double across) {
    const QRectF at = strip();
    return {at.left() + (across * at.width()), at.center().y()};
  }
  /// An item's place in the window.
  [[nodiscard]] static QRectF in_window(const QQuickItem& item) {
    return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
  }
  /// Every item named `name` that shows in the dialog.
  [[nodiscard]] QList<QQuickItem*> shown(const char* name) {
    return all(*harness().window().contentItem(), name);
  }
};

}  // namespace mov::test::expanded_chart
