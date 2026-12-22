// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Qt Graphs facts Phase 5's chart rests on (C1 of docs/chart-design.md,
// its questions P1-P10), checked against Qt 6.11.3 as it behaves, so that a
// Qt update that changes one fails here first. Label gui: they render (on
// Linux under xvfb-run with Mesa). The software renderer's facts (P8):
// test_graphs_software.cpp. Measured on the dev host under Xvfb and
// llvmpipe, 2026-12-22 (indicative only, a software rasterizer):
//
//   P1  2,000 idle LineSeries (made, added, never filled) beside 5 active
//       ones of 1,600 points: replace() of the 5 took 1.6 ms p50 against
//       1.2 ms alone; frames unchanged (about 28 ms an unchanged frame,
//       60 ms to the second frame after a refill, either way); adding the
//       2,000 took 109 ms and 1.5 MB. 8,000 points split over n lines: no
//       change up to n = 128 (replace 1.2-1.6 ms, 60-65 ms to the second
//       frame); n = 512: replace 7.9 ms, 102 ms. ("[benchmark]" below.)
//   P9  libQt6Graphs.so.6 (1.8 MB) needs QuickShapes, Quick3D,
//       Quick3DRuntimeRender, Quick3DUtils, ShaderTools, OpenGL, QmlMeta,
//       QmlModels, QmlWorkerScript, Concurrent and libGL; its qmldir
//       `depends QtQuick3D`. A lines-only use cannot drop the Quick3D
//       libraries: libQt6Graphs.so.6 itself links them.

#include <QtGraphs/QLineSeries>
#include <QtGraphs/QXYSeries>

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QMetaEnum>
#include <QMetaObject>
#include <QPointF>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QRectF>
#include <QSharedPointer>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

#include "graphs_probe.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace std::chrono_literals;
namespace g = mov::test::graphs;

namespace {

// What the plain-text check reports for each text item Qt Graphs' axis
// renderer makes on its own: an empty QQuickText in AutoText.
const QString graphs_own_text =
    QStringLiteral(R"(QQuickText "" AutoText in AxisRenderer)");

/// The name `object`'s enum `enum_name` gives its property `property`.
QString enum_key(const QObject& object, const char* enum_name,
                 const char* property) {
  const QMetaObject& meta = *object.metaObject();
  const QMetaEnum values = meta.enumerator(meta.indexOfEnumerator(enum_name));
  return QString::fromLatin1(
      values.valueToKey(object.property(property).toULongLong()));
}

/// A line made from the probe's Component in JavaScript
/// (Component.createObject(parent)).
QPointer<QObject> line_from_javascript(mov::test::QuickHarness& harness,
                                       QObject* parent) {
  QLineSeries* made = nullptr;
  REQUIRE(QMetaObject::invokeMethod(&harness.root(), "makeLine",
                                    Q_RETURN_ARG(QLineSeries*, made),
                                    Q_ARG(QObject*, parent)));
  REQUIRE(made != nullptr);
  return QPointer<QObject>{made};
}

/// Collects the engine's garbage, letting the deferred deletes it posts
/// run, three times over.
void collect_garbage(mov::test::QuickHarness& harness,
                     g::FrameCounter& frames) {
  for (int i = 0; i < 3; ++i) {
    harness.engine().collectGarbage();
    REQUIRE(frames.wait(2));
  }
}

}  // namespace

TEST_CASE("Qt Graphs makes text items of its own with every axis label off",
          "[graphs]") {
  // P7. Labels off (the plan: our NumberLabel overlay draws them) or the
  // value axis hidden, the axis renderer still makes QQuickText items in
  // AutoText (two shown, empty: the axis titles; a pool of hidden ones):
  // the plain-text check must skip them by type.
  for (const bool axis_visible : {true, false}) {
    mov::test::QuickHarness harness;
    harness.expect_non_plain_text();
    static_cast<void>(mov::test::require_loaded(harness.load(
        QStringLiteral("MetOceanViewerTests"), QStringLiteral("GraphsProbe"),
        {{QStringLiteral("labelsShown"), false},
         {QStringLiteral("delegated"), false},
         {QStringLiteral("valueAxisVisible"), axis_visible}})));
    g::show_exposed(harness);
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.wait(3));
    INFO("value axis visible: " << axis_visible);
    const QStringList found = harness.non_plain_text();
    REQUIRE_FALSE(found.isEmpty());
    for (const QString& item : found) {
      CHECK(item.toStdString() == graphs_own_text.toStdString());
    }
  }
}

TEST_CASE("Qt Graphs' value labels through a NumberLabel delegate",
          "[graphs]") {
  // The alternative to our overlay: the labels themselves are NumberLabels
  // in plain text, but the axis renderer's own empty items remain.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness, g::Labels::number_label);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(3));
  QStringList shown_labels;
  for (const QString& item : g::text_items_under(graphs)) {
    if (item.startsWith(u"NumberLabel") and not item.endsWith(u" hidden")) {
      shown_labels.push_back(item.section(u'"', 1, 1));
      CHECK(item.endsWith(u" PlainText"));
    }
  }
  CHECK(shown_labels == QStringList{QStringLiteral("0.0"), QStringLiteral("2.0"),
                                    QStringLiteral("4.0"), QStringLiteral("6.0"),
                                    QStringLiteral("8.0"),
                                    QStringLiteral("10.0")});
  for (const QString& item : harness.non_plain_text()) {
    CHECK(item.toStdString() == graphs_own_text.toStdString());
  }
}

TEST_CASE("Stacked GraphsViews share their plot area's edges", "[graphs]") {
  // P3. Value ranges of different widths (0-1 and +-12,500), labels on or
  // off: the plot areas are equal. A visible ValueAxis reserves a fixed
  // 60 px left of the plot (labels 40, ticks 15, gap 5: QGraphsView's
  // private defaults, labels shown or not); a hidden one reserves nothing,
  // so the plot area is the margins, which the chart can set to its gutter.
  constexpr double margin_left = 48.0;  // GraphsStackProbe's margins
  constexpr double margin_top = 4.0;
  constexpr double margin_right = 8.0;
  constexpr double margin_bottom = 4.0;
  constexpr double visible_axis = 60.0;
  for (const bool axis_visible : {true, false}) {
    for (const bool labels_shown : {false, true}) {
      mov::test::QuickHarness harness;
      harness.expect_non_plain_text();
      // A pointer, not a reference: GCC 14's -Wdangling-reference.
      const QObject* const probe = &mov::test::require_loaded(harness.load(
          QStringLiteral("MetOceanViewerTests"),
          QStringLiteral("GraphsStackProbe"),
          {{QStringLiteral("labelsShown"), labels_shown},
           {QStringLiteral("valueAxisVisible"), axis_visible}}));
      g::show_exposed(harness);
      g::FrameCounter frames{harness.window()};
      REQUIRE(frames.wait(3));
      INFO("value axis visible: " << axis_visible
                                  << ", labels shown: " << labels_shown);
      const QRectF upper = g::plot_area(*harness.find(QStringLiteral("upper")));
      const QRectF lower = g::plot_area(*harness.find(QStringLiteral("lower")));
      CHECK(upper == lower);
      const double left = margin_left + (axis_visible ? visible_axis : 0.0);
      const double pane_height = probe->property("height").toDouble() / 2.0;
      CHECK(upper == QRectF{left, margin_top,
                            probe->property("width").toDouble() - left -
                                margin_right,
                            pane_height - margin_top - margin_bottom});
    }
  }
}

TEST_CASE("dataPointCoordinatesAt maps plot-area pixels as the chart will",
          "[graphs]") {
  // P4. dataPointCoordinatesAt(x, y) takes pixels relative to the plot
  // area's top left, not the GraphsView's: with those, the linear mapping
  // from the window and the plot area agrees with it at the corners and
  // the centre within 0.5 px.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(2));
  auto* const line =
      qobject_cast<QLineSeries*>(&g::add_line(graphs, harness.root()));
  REQUIRE(line != nullptr);
  line->replace(g::flat_line(2.0));
  REQUIRE(frames.wait(2));
  const QRectF plot = g::plot_area(graphs);
  // The probe's margins and visible value axis put the plot off the origin
  // on both axes, so a mapping that ignored either would show here.
  REQUIRE(plot.x() > 0.0);
  REQUIRE(plot.y() > 0.0);
  const double px_per_ms = plot.width() / g::x_max_ms;
  const double px_per_unit = plot.height() / g::y_max;
  for (const QPointF data :
       {QPointF{0.0, 0.0}, QPointF{g::x_max_ms, 0.0}, QPointF{0.0, g::y_max},
        QPointF{g::x_max_ms, g::y_max}, QPointF{500.0, 5.0}}) {
    const QPointF pixel = g::to_pixel(graphs, data.x(), data.y());
    const QPointF back = line->dataPointCoordinatesAt(pixel.x() - plot.x(),
                                                      pixel.y() - plot.y());
    INFO("data (" << data.x() << ", " << data.y() << "), back (" << back.x()
                  << ", " << back.y() << ")");
    CHECK(std::abs(back.x() - data.x()) * px_per_ms <= 0.5);
    CHECK(std::abs(back.y() - data.y()) * px_per_unit <= 0.5);
  }
}

TEST_CASE("Who owns a line added to a GraphsView", "[graphs]") {
  // P2. addSeries neither parents nor owns what it is given, and
  // removeSeries neither deletes nor reparents it. A line made with no
  // parent in JavaScript is JavaScript's, and the collector deletes it while
  // the view still draws it; with the GraphsView as its parent, or set to
  // CppOwnership, it survives. A line made by QQmlComponent::create in C++
  // is C++'s, with no parent.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(2));
  const auto add = [&graphs](QObject* line) {
    REQUIRE(QMetaObject::invokeMethod(&graphs, "addSeries",
                                      Q_ARG(QObject*, line)));
  };

  auto* const component =
      harness.root().property("lineComponent").value<QQmlComponent*>();
  REQUIRE(component != nullptr);
  const std::unique_ptr<QObject> created{
      component->create(qmlContext(&graphs))};
  const QPointer<QObject> from_cpp{created.get()};
  REQUIRE(from_cpp);
  CHECK(QQmlEngine::objectOwnership(from_cpp) == QQmlEngine::CppOwnership);
  add(from_cpp);
  CHECK(from_cpp->parent() == nullptr);

  const QPointer<QObject> unparented = line_from_javascript(harness, nullptr);
  CHECK(QQmlEngine::objectOwnership(unparented) ==
        QQmlEngine::JavaScriptOwnership);
  add(unparented);
  CHECK(unparented->parent() == nullptr);
  const QPointer<QObject> parented = line_from_javascript(harness, &graphs);
  CHECK(QQmlEngine::objectOwnership(parented) ==
        QQmlEngine::JavaScriptOwnership);
  add(parented);
  const QPointer<QObject> cpp_owned = line_from_javascript(harness, &graphs);
  QQmlEngine::setObjectOwnership(cpp_owned, QQmlEngine::CppOwnership);
  add(cpp_owned);

  collect_garbage(harness, frames);
  CHECK(unparented.isNull());
  CHECK_FALSE(parented.isNull());
  CHECK_FALSE(cpp_owned.isNull());
  CHECK_FALSE(from_cpp.isNull());

  REQUIRE(QMetaObject::invokeMethod(&graphs, "removeSeries",
                                    Q_ARG(QObject*, from_cpp.data())));
  REQUIRE(frames.wait(2));
  REQUIRE_FALSE(from_cpp.isNull());
  CHECK(from_cpp->parent() == nullptr);
}

TEST_CASE("A refilled line is drawn in the next frame", "[graphs]") {
  // P5 and the "second frame" of the first design. Qt Graphs draws every
  // XY series as a ShapePath of one QQuickShape, which the test can reach
  // (a child item of the GraphsView, read through its properties). It is
  // not asynchronous, so its status stays Ready and a frame rendered right
  // after replace() already shows the new points: waiting for one frame is
  // enough, and there is no status change to wait for. grabToImage (item 3,
  // a note only: PNG export paints its own image) at twice the size renders
  // the new points too.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(2));
  QXYSeries& line = g::add_line(graphs, harness.root());
  line.replace(g::flat_line(2.0));
  REQUIRE(frames.wait(2));
  const QColor color = harness.root().property("lineColor").value<QColor>();
  const QPointF low = g::to_pixel(graphs, 500.0, 2.0);
  const QPointF high = g::to_pixel(graphs, 500.0, 8.0);

  const QList<QQuickItem*> shapes = g::shapes_under(graphs);
  REQUIRE(shapes.size() == 1);
  const QQuickItem& shape = *shapes.front();
  INFO("renderer: " << enum_key(shape, "RendererType", "rendererType")
                            .toStdString());
  CHECK_FALSE(shape.property("asynchronous").toBool());
  CHECK(enum_key(shape, "Status", "status") == u"Ready");

  line.replace(g::flat_line(8.0));
  CHECK(enum_key(shape, "Status", "status") == u"Ready");
  const QImage next = harness.window().grabWindow();
  CHECK(g::shows(next, high, color));
  CHECK_FALSE(g::shows(next, low, color));

  line.replace(g::flat_line(2.0));
  const QSize doubled = (graphs.size() * 2.0).toSize();
  const QSharedPointer<QQuickItemGrabResult> grab = graphs.grabToImage(doubled);
  REQUIRE(grab);
  bool ready = false;
  QObject::connect(grab.data(), &QQuickItemGrabResult::ready, &graphs,
                   [&ready] { ready = true; });
  REQUIRE(mov::test::drive_until([&ready] { return ready; }, 10s));
  const QImage grabbed = grab->image();
  CHECK(grabbed.size() == doubled);
  CHECK(g::shows(grabbed, low, color, 2.0));
  CHECK_FALSE(g::shows(grabbed, high, color, 2.0));
}

TEST_CASE("A ScatterSeries makes one item per point", "[graphs]") {
  // P6. Without a pointDelegate, each marker is still a QQuickItem: markers
  // cannot be a ScatterSeries over many points.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(2));
  auto* const component =
      harness.root().property("scatterComponent").value<QQmlComponent*>();
  REQUIRE(component != nullptr);
  QObject* const scatter = component->create(qmlContext(&graphs));
  REQUIRE(scatter != nullptr);
  scatter->setParent(&graphs);
  REQUIRE(QMetaObject::invokeMethod(&graphs, "addSeries",
                                    Q_ARG(QObject*, scatter)));
  REQUIRE(frames.wait(2));
  const qsizetype before = graphs.findChildren<QQuickItem*>().size();
  constexpr qsizetype markers = 200;
  QList<QPointF> points;
  for (qsizetype i = 0; i < markers; ++i) {
    points.push_back(QPointF{5.0 * static_cast<double>(i), 2.0});
  }
  qobject_cast<QXYSeries*>(scatter)->replace(points);
  REQUIRE(frames.wait(3));
  CHECK(graphs.findChildren<QQuickItem*>().size() - before == markers);
}

TEST_CASE("A dashed line 1.5 px wide renders as set", "[graphs]") {
  // P10 on Mesa (the owner's GPUs: GH1). dashPattern is in line widths, as
  // QPen's: [4, 3] at width 1.5 draws dashes of 6 px and gaps of 4.5 px
  // (antialiased: 7-8 lit, 3 clear). The 1.5 px line covers two rows
  // partly.
  mov::test::QuickHarness harness;
  harness.expect_non_plain_text();
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.wait(2));
  auto* const line =
      qobject_cast<QLineSeries*>(&g::add_line(graphs, harness.root()));
  REQUIRE(line != nullptr);
  line->setStrokeStyle(QLineSeries::StrokeStyle::DashLine);
  line->setDashPattern({4.0, 3.0});
  line->setWidth(1.5);
  line->replace(g::flat_line(5.0));
  REQUIRE(frames.wait(3));
  const QImage image = harness.window().grabWindow();
  const QRectF plot = g::plot_area(graphs);
  const int row = static_cast<int>(g::to_pixel(graphs, 0.0, 5.0).y());
  const auto lit = [&image](int x, int y) {
    return image.pixelColor(x, y).lightness() < 240;
  };
  const auto lit_rows_at = [&lit, row](int x) {
    int rows = 0;
    for (int y = row - 4; y <= row + 4; ++y) {
      rows += lit(x, y) ? 1 : 0;
    }
    return rows;
  };

  // Across the line, inside a dash: the lit rows, none fully the line's
  // color (two rows partly covered).
  int across_x = static_cast<int>(plot.center().x());
  while (lit_rows_at(across_x) == 0 or lit_rows_at(across_x - 1) == 0 or
         lit_rows_at(across_x + 1) == 0) {
    ++across_x;
    REQUIRE(across_x < static_cast<int>(plot.right()));
  }
  CHECK(lit_rows_at(across_x) == 2);
  for (int y = row - 4; y <= row + 4; ++y) {
    CHECK(image.pixelColor(across_x, y) != line->color());
  }

  // Along the line: the lengths of its lit and clear runs.
  std::vector<int> on;
  std::vector<int> off;
  const int first_x = static_cast<int>(plot.x()) + 2;
  bool was_lit = lit_rows_at(first_x) > 0;
  int run = 0;
  for (int x = first_x; x < static_cast<int>(plot.right()) - 2; ++x) {
    const bool now = lit_rows_at(x) > 0;
    if (now == was_lit) {
      ++run;
      continue;
    }
    (was_lit ? on : off).push_back(run);
    was_lit = now;
    run = 1;
  }
  REQUIRE(on.size() > 4);
  REQUIRE(off.size() > 4);
  // The first run of each kind may be cut by the plot's edge.
  for (std::size_t i = 1; i < on.size(); ++i) {
    INFO("dash " << i << ": " << on[i] << " px");
    CHECK((on[i] >= 6 and on[i] <= 9));
  }
  for (std::size_t i = 1; i < off.size(); ++i) {
    INFO("gap " << i << ": " << off[i] << " px");
    CHECK((off[i] >= 2 and off[i] <= 5));
  }
}

namespace {

// The process's resident memory in KiB (Linux; 0 elsewhere).
long resident_kib() {
  std::ifstream statm{"/proc/self/statm"};
  long pages = 0;
  long resident = 0;
  statm >> pages >> resident;
  return resident * 4;
}

double elapsed_ms(const QElapsedTimer& timer) {
  return static_cast<double>(timer.nsecsElapsed()) / 1e6;
}

struct RefillCost {
  double replace_p50_ms;
  double replace_p95_ms;
  double second_frame_p50_ms;  // from the refill to the second frame swapped
  double second_frame_p95_ms;
};

// 21 refills of `lines` with `points` points each, side by side across x.
RefillCost measure_refills(g::FrameCounter& frames,
                           const std::vector<QXYSeries*>& lines,
                           qsizetype points) {
  constexpr std::size_t refills = 21;
  std::vector<double> replace_ms;
  std::vector<double> frame_ms;
  const auto count = static_cast<double>(lines.size());
  for (std::size_t refill = 0; refill < refills; ++refill) {
    QElapsedTimer timer;
    timer.start();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const double first = g::x_max_ms * static_cast<double>(i) / count;
      const double span = g::x_max_ms / count;
      QList<QPointF> line;
      line.reserve(points);
      for (qsizetype k = 0; k < points; ++k) {
        const auto phase = static_cast<std::size_t>(k) + refill;
        const double wiggle = static_cast<double>(phase % 7) / 2.0;
        line.push_back(QPointF{first + span * static_cast<double>(k) /
                                           static_cast<double>(points - 1),
                               5.0 + (phase % 2 == 0 ? wiggle : -wiggle)});
      }
      lines[i]->replace(line);
    }
    replace_ms.push_back(elapsed_ms(timer));
    REQUIRE(frames.wait(2));
    frame_ms.push_back(elapsed_ms(timer));
  }
  std::ranges::sort(replace_ms);
  std::ranges::sort(frame_ms);
  return RefillCost{.replace_p50_ms = replace_ms[refills / 2],
                    .replace_p95_ms = replace_ms[refills - 2],
                    .second_frame_p50_ms = frame_ms[refills / 2],
                    .second_frame_p95_ms = frame_ms[refills - 2]};
}

void print(const RefillCost& cost) {
  std::cout << " replace p50 " << cost.replace_p50_ms << " ms, p95 "
            << cost.replace_p95_ms << " ms; to the second frame p50 "
            << cost.second_frame_p50_ms << " ms, p95 "
            << cost.second_frame_p95_ms << " ms\n";
}

}  // namespace

TEST_CASE("Cost of the number of LineSeries in one GraphsView",
          "[graphs-cost][.][benchmark]") {
  // P1 and K2's cap: 8,000 points split over n lines (gap runs), refilled.
  // Measures only; the numbers are in this file's header comment.
  constexpr qsizetype total_points = 8000;
  for (const qsizetype count : {1, 8, 32, 128, 512}) {
    mov::test::QuickHarness harness;
    harness.expect_non_plain_text();
    QQuickItem& graphs = g::load_probe(harness);
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.wait(2));
    std::vector<QXYSeries*> lines;
    for (qsizetype i = 0; i < count; ++i) {
      lines.push_back(&g::add_line(graphs, harness.root()));
    }
    const qsizetype points = std::max<qsizetype>(2, total_points / count);
    std::cout << count << " lines of " << points << " points:";
    print(measure_refills(frames, lines, points));
  }
}

TEST_CASE("Cost of idle LineSeries beside active ones",
          "[graphs-cost][.][benchmark]") {
  // P1: 2,000 lines added and never filled beside 5 refilled ones of 1,600
  // points, against the 5 alone. Measures only.
  for (const int idle : {0, 2000}) {
    mov::test::QuickHarness harness;
    harness.expect_non_plain_text();
    QQuickItem& graphs = g::load_probe(harness);
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.wait(2));
    const long before_kib = resident_kib();
    QElapsedTimer adding;
    adding.start();
    for (int i = 0; i < idle; ++i) {
      static_cast<void>(g::add_line(graphs, harness.root()));
    }
    const double add_ms = elapsed_ms(adding);
    REQUIRE(frames.wait(2));
    const long idle_kib = resident_kib() - before_kib;
    std::vector<QXYSeries*> active;
    for (int i = 0; i < 5; ++i) {
      active.push_back(&g::add_line(graphs, harness.root()));
    }
    const RefillCost cost = measure_refills(frames, active, 1600);
    std::vector<double> unchanged_ms;
    for (int i = 0; i < 21; ++i) {
      QElapsedTimer timer;
      timer.start();
      REQUIRE(frames.wait(1));
      unchanged_ms.push_back(elapsed_ms(timer));
    }
    std::ranges::sort(unchanged_ms);
    std::cout << idle << " idle lines (added in " << add_ms << " ms, "
              << idle_kib
              << " KiB), 5 active of 1600 points: unchanged frame p50 "
              << unchanged_ms[10] << " ms;";
    print(cost);
  }
}
