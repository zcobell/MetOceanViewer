// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Details panel's chart (src/ui/qml/chart/ChartView.qml) on a card of its
// own, over an app::Chart whose time the test moves: what stands where in it.
// Shared by test_chart_view.cpp (label qt) and test_chart_view_pixels.cpp
// (label gui).

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>

#include "../app/chart_test_support.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/time.hpp"
#include "mov/test/design.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test::chart_view {

using namespace std::chrono_literals;

/// The view on a card, as wide as in the Details panel.
inline const QByteArray card = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Rectangle {
    id: card
    required property Chart chart
    width: 472
    height: 440
    color: Tokens.surfaceSolid
    ChartView {
        objectName: "chartView"
        width: parent.width
        chart: card.chart
        surface: card.chart.panel
        Accessible.name: "Water level chart, Pensacola"
    }
}
)";

class ChartViewRig {
 public:
  explicit ChartViewRig(app::ChartContent content,
                        core::Time now = chart::t0 + 72h)
      : time_{now} {
    chart_.set_content(std::move(content), app::Reset{});
    static_cast<void>(require_loaded(harness_.load_source(
        card, {{QStringLiteral("chart"),
                QVariant::fromValue(static_cast<QObject*>(&chart_))}})));
    // Exposed, not active, which Xvfb without a window manager may never
    // report.
    QQuickWindow& window = harness_.window();
    window.show();
    REQUIRE(drive_until([&window] { return window.isExposed(); }, 5s));
    settle();
  }

  [[nodiscard]] app::Chart& chart() noexcept { return chart_; }
  [[nodiscard]] app::ChartSurface& surface() noexcept {
    return *chart_.panel();
  }
  [[nodiscard]] QuickHarness& harness() noexcept { return harness_; }
  [[nodiscard]] QQuickItem& view() {
    return *item_named(harness_, "chartView");
  }

  /// Runs the surface's turns until view and surface have nothing more to
  /// tell each other: a frame, then one for the gutter that its labels need.
  void settle() {
    for (int turn = 0; turn < 3; ++turn) {
      time_.advance(0ms);
      static_cast<void>(grab());  // lays the columns out
    }
  }

  [[nodiscard]] QImage grab() { return harness_.window().grabWindow(); }

  void set_token(const char* input, bool on) {
    REQUIRE(design_tokens(harness_).setProperty(input, on));
  }

  /// Every shown item named `name` under `under`, in visual order.
  [[nodiscard]] static QList<QQuickItem*> all(const QQuickItem& under,
                                              const char* name) {
    QList<QQuickItem*> found;
    collect(under, QString::fromLatin1(name), found);
    return found;
  }
  [[nodiscard]] QList<QQuickItem*> all(const char* name) {
    return all(view(), name);
  }

  /// Where an item is in the view.
  [[nodiscard]] QRectF place(const QQuickItem& item) {
    return item.mapRectToItem(&view(),
                              QRectF{0, 0, item.width(), item.height()});
  }
  /// The plot of a pane in the view.
  [[nodiscard]] QRectF plot(int row) {
    return place(*item_in(pane(row), "lines"));
  }
  [[nodiscard]] QQuickItem& pane(int row) {
    return *item_named(
        harness_, QStringLiteral("pane%1").arg(row).toLatin1().constData());
  }

 private:
  static void collect(const QQuickItem& item, const QString& name,
                      QList<QQuickItem*>& found) {
    for (QQuickItem* const child : item.childItems()) {
      if (not child->isVisible()) {
        continue;
      }
      if (child->objectName() == name) {
        found.push_back(child);
      }
      collect(*child, name, found);
    }
  }

  ManualTime time_;
  app::Chart chart_{time_, time_};
  QuickHarness harness_;
};

/// The gauge's three days with all three series shown: two panes.
[[nodiscard]] inline app::ChartContent whole_gauge() {
  std::vector<app::ChartSeries> series;
  for (const chart::SeriesSpec& spec : chart::gauge_specs()) {
    series.push_back(chart::chart_series(spec, chart::station("8729840")));
    series.back().starts_visible = true;
  }
  return chart::content_of(std::move(series));
}

}  // namespace mov::test::chart_view
