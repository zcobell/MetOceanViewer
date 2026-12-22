// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Qt Graphs probe (C1 of docs/chart-design.md): GraphsProbe.qml in a
// QuickHarness, lines made from its Component and filled from C++ as
// Phase 5's GraphsLineFeeder will (K6), and what the tests read back.
// Shared by test_graphs_facts.cpp (label gui: Xvfb, Mesa) and
// test_graphs_software.cpp (label qt: Qt Quick's software renderer).

#include <QtGraphs/QXYSeries>

#include <QColor>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>

#include "mov/test/plain_text.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test::graphs {

using namespace std::chrono_literals;

/// GraphsProbe.qml's axes: x 0 to 1000 ms, y 0 to 10.
inline constexpr double x_max_ms = 1000.0;
inline constexpr double y_max = 10.0;

/// What GraphsProbe's value axis labels are: none (the chart's plan), Qt
/// Graphs' own, or NumberLabels through its labelDelegate.
enum class Labels { none, own, number_label };

/// Shows `harness`'s window and waits until it is exposed: not active,
/// which Xvfb without a window manager may never report.
inline void show_exposed(QuickHarness& harness) {
  QQuickWindow& window = harness.window();
  window.show();
  REQUIRE(drive_until([&window] { return window.isExposed(); }, 5s));
}

/// Loads GraphsProbe with `labels` and shows it. Returns the GraphsView.
inline QQuickItem& load_probe(QuickHarness& harness,
                              Labels labels = Labels::none) {
  static_cast<void>(require_loaded(harness.load(
      QStringLiteral("MetOceanViewerTests"), QStringLiteral("GraphsProbe"),
      {{QStringLiteral("labelsShown"), labels != Labels::none},
       {QStringLiteral("delegated"), labels == Labels::number_label}})));
  show_exposed(harness);
  QQuickItem* const graphs = harness.find(QStringLiteral("graphs"));
  REQUIRE(graphs != nullptr);
  return *graphs;
}

/// Counts the window's swapped frames, on the thread that renders them.
class FrameCounter {
 public:
  explicit FrameCounter(QQuickWindow& window)
      : window_{&window},
        connection_{QObject::connect(
            &window, &QQuickWindow::frameSwapped, &window,
            [this] { count_.fetch_add(1); }, Qt::DirectConnection)} {}
  FrameCounter(const FrameCounter&) = delete;
  FrameCounter& operator=(const FrameCounter&) = delete;
  FrameCounter(FrameCounter&&) = delete;
  FrameCounter& operator=(FrameCounter&&) = delete;
  ~FrameCounter() { QObject::disconnect(connection_); }

  [[nodiscard]] int count() const { return count_.load(); }

  /// Asks for frames until `frames` more have been swapped; false after
  /// `timeout`.
  [[nodiscard]] bool wait(int frames,
                          std::chrono::milliseconds timeout = 10s) {
    const int target = count() + frames;
    return drive_until(
        [this, target] {
          window_->update();
          return count() >= target;
        },
        timeout);
  }

 private:
  QQuickWindow* window_;
  std::atomic<int> count_{0};
  QMetaObject::Connection connection_;
};

/// A line made from the probe's lineComponent in the GraphsView's context,
/// added through GraphsView.addSeries (a Q_INVOKABLE of the private
/// QGraphsView: called through the meta-object, never by its header), as
/// the feeder will. Empty until replace().
inline QXYSeries& add_line(QQuickItem& graphs, const QObject& probe) {
  auto* const component = probe.property("lineComponent").value<QQmlComponent*>();
  REQUIRE(component != nullptr);
  QObject* const made = component->create(qmlContext(&graphs));
  REQUIRE(made != nullptr);
  // The view does not own what addSeries is given (C1): the probe parents
  // it, so the GraphsView's destruction takes it.
  made->setParent(&graphs);
  REQUIRE(QMetaObject::invokeMethod(&graphs, "addSeries",
                                    Q_ARG(QObject*, made)));
  auto* const series = qobject_cast<QXYSeries*>(made);
  REQUIRE(series != nullptr);
  return *series;
}

/// A horizontal line at `value` across the x axis, in `points` points.
inline QList<QPointF> flat_line(double value, qsizetype points = 2) {
  QList<QPointF> line;
  line.reserve(points);
  for (qsizetype i = 0; i < points; ++i) {
    line.push_back(QPointF{x_max_ms * static_cast<double>(i) /
                               static_cast<double>(points - 1),
                           value});
  }
  return line;
}

/// The GraphsView's plot area, in its own coordinates.
[[nodiscard]] inline QRectF plot_area(const QQuickItem& graphs) {
  return graphs.property("plotArea").toRectF();
}

/// Where (x in ms, value) is drawn, in the GraphsView's coordinates.
[[nodiscard]] inline QPointF to_pixel(const QQuickItem& graphs, double x_ms,
                                      double value) {
  const QRectF plot = plot_area(graphs);
  return QPointF{plot.x() + x_ms / x_max_ms * plot.width(),
                 plot.y() + (1.0 - value / y_max) * plot.height()};
}

/// Whether `actual` is `expected` within `tolerance` per channel (a 2 px
/// line is antialiased at its edges; its centre row is the color).
[[nodiscard]] inline bool near(QColor actual, QColor expected,
                               int tolerance = 48) {
  return std::abs(actual.red() - expected.red()) <= tolerance and
         std::abs(actual.green() - expected.green()) <= tolerance and
         std::abs(actual.blue() - expected.blue()) <= tolerance;
}

/// Whether `image` (of the GraphsView at `scale` × its size) shows
/// `color` at or one pixel beside `at` (GraphsView coordinates), in the
/// row of a horizontal line.
[[nodiscard]] inline bool shows(const QImage& image, QPointF at, QColor color,
                                double scale = 1.0) {
  const int x = static_cast<int>(at.x() * scale);
  const int y = static_cast<int>(at.y() * scale);
  for (int dy = -1; dy <= 1; ++dy) {
    if (y + dy >= 0 and y + dy < image.height() and x >= 0 and
        x < image.width() and near(image.pixelColor(x, y + dy), color)) {
      return true;
    }
  }
  return false;
}

/// The text items (mov::test::is_text_item) among `root`'s visual
/// descendants, one line each: `<C++ class> "<text>" <textFormat>[ hidden]`,
/// where the class is the item's own (NumberLabel_QMLTYPE_n for ours).
[[nodiscard]] inline QStringList text_items_under(const QQuickItem& root) {
  QStringList found;
  const auto walk = [&found](const auto& self, const QQuickItem& item) -> void {
    for (QQuickItem* const child : item.childItems()) {
      if (is_text_item(*child)) {
        const char* const format = detail::text_format_key(*child);
        found.push_back(
            QString::fromLatin1(child->metaObject()->className()) +
            QStringLiteral(" \"") + child->property("text").toString() +
            QStringLiteral("\" ") +
            (format == nullptr ? QStringLiteral("?")
                               : QString::fromLatin1(format)) +
            (child->isVisible() ? QString{} : QStringLiteral(" hidden")));
      }
      self(self, *child);
    }
  };
  walk(walk, root);
  return found;
}

/// The Qt Quick Shapes (QQuickShape) among `root`'s visual descendants.
[[nodiscard]] inline QList<QQuickItem*> shapes_under(const QQuickItem& root) {
  QList<QQuickItem*> found;
  const auto walk = [&found](const auto& self, const QQuickItem& item) -> void {
    for (QQuickItem* const child : item.childItems()) {
      if (child->inherits("QQuickShape")) {
        found.push_back(child);
      }
      self(self, *child);
    }
  };
  walk(walk, root);
  return found;
}

}  // namespace mov::test::graphs
