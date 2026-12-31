// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Details panel's chart (src/ui/qml/chart/ChartView.qml) on a card of its
// own, over an app::Chart whose time the test moves: what stands where in it.
// Shared by test_chart_view.cpp and test_chart_interaction.cpp (label qt) and
// their two *_pixels.cpp (label gui).

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

#include "../app/chart_test_support.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/time.hpp"
#include "mov/test/design.hpp"
#include "mov/test/manual_time.hpp"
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

/// What a ChartViewRig loads, given the `chart`, and what it looks at there.
struct Scene {
  QByteArray source;
  /// The ChartView's objectName.
  const char* view;
  /// Whether that shows Chart::expanded, not Chart::panel.
  bool expanded;
};

class ChartViewRig {
 public:
  explicit ChartViewRig(app::ChartContent content,
                        core::Time now = chart::t0 + 73h)
      : ChartViewRig{
            std::move(content), now,
            Scene{.source = card, .view = "chartView", .expanded = false}} {}
  ChartViewRig(app::ChartContent content, core::Time now, const Scene& scene)
      : time_{now}, view_{scene.view}, expanded_{scene.expanded} {
    chart_.set_content(std::move(content), app::Reset{});
    static_cast<void>(require_loaded(harness_.load_source(
        scene.source,
        {{QStringLiteral("chart"),
          QVariant::fromValue(static_cast<QObject*>(&chart_))}})));
    REQUIRE(harness_.expose());
    settle();
  }

  [[nodiscard]] app::Chart& chart() noexcept { return chart_; }
  [[nodiscard]] app::ChartSurface& surface() noexcept {
    return expanded_ ? *chart_.expanded() : *chart_.panel();
  }
  [[nodiscard]] QuickHarness& harness() noexcept { return harness_; }
  [[nodiscard]] QQuickItem& view() { return *item_named(harness_, view_); }

  /// One turn of the surface, and the view laid out over its frame. Returns
  /// how many frames were drawn: 0 when there was nothing to do.
  std::uint32_t turn() {
    time_.advance(0ms);
    static_cast<void>(grab());
    return surface().take_costs().drawings;
  }

  /// Turns until view and surface have nothing more to tell each other.
  /// Returns the frames that took: one, and one more for another gutter.
  std::uint32_t settle() {
    constexpr int most_turns = 6;
    std::uint32_t drawings = 0;
    for (int i = 0; i < most_turns; ++i) {
      const std::uint32_t drawn = turn();
      if (drawn == 0) {
        return drawings;
      }
      drawings += drawn;
    }
    FAIL("The chart asks for a frame on every turn");
    return drawings;
  }

  /// The clock goes on, and the view follows.
  void advance(std::chrono::milliseconds by) {
    time_.advance(by);
    static_cast<void>(settle());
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
    return *item_in(view(),
                    QStringLiteral("pane%1").arg(row).toLatin1().constData());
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
  const char* view_;
  bool expanded_;
};

/// Content of `specs` with every series shown.
[[nodiscard]] inline app::ChartContent all_shown(
    const std::vector<chart::SeriesSpec>& specs) {
  std::vector<app::ChartSeries> series;
  for (const chart::SeriesSpec& spec : specs) {
    series.push_back(chart::chart_series(spec, chart::station("8729840")));
    series.back().starts_visible = true;
  }
  return chart::content_of(std::move(series));
}

/// The gauge's three days with all three series shown: two panes.
[[nodiscard]] inline app::ChartContent whole_gauge() {
  return all_shown(chart::gauge_specs());
}

/// The items' own texts, in their order.
[[nodiscard]] inline QStringList texts(const QList<QQuickItem*>& items) {
  return app::to_list(items | std::views::transform([](const QQuickItem* item) {
                        return item->property("text").toString();
                      }));
}

}  // namespace mov::test::chart_view
