// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Qt Graphs facts Phase 5's chart rests on (C1 of docs/chart-design.md,
// its questions P1-P10, and P11 and P12 of C16; the answers and measurements
// are its §2.4), checked against Qt 6.11.3 as it behaves, so that a Qt update
// that changes one fails here first. Label gui: they render (on Linux under
// xvfb-run with Mesa), and mov_ui_tests_graphs_dpr2 runs them again at a device
// pixel ratio of 2: every pixel read is in logical px. The software
// renderer's facts (P8): test_graphs_software.cpp. The P1 measurements are
// the hidden "[benchmark]" cases at the end, which only print.

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QPointF>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QRectF>
#include <QSet>
#include <QSharedPointer>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtGraphs/QLineSeries>
#include <QtGraphs/QXYSeries>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <unistd.h>
#endif

#include "graphs_probe.hpp"
#include "mov/test/plain_text.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace std::chrono_literals;
namespace g = mov::test::graphs;

namespace {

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

/// Collects the engine's garbage and runs the deferred deletes it posts,
/// three times over.
void collect_garbage(mov::test::QuickHarness& harness) {
  for (int i = 0; i < 3; ++i) {
    harness.engine().collectGarbage();
    mov::test::flush_deferred_deletes();
  }
}

/// How many series the GraphsView holds (its seriesList).
qsizetype series_count(QQuickItem& graphs) {
  const QQmlListReference series{&graphs, "seriesList"};
  REQUIRE(series.isValid());
  return series.count();
}

}  // namespace

TEST_CASE("Qt Graphs makes text items of its own with every axis label off",
          "[graphs]") {
  // P7. Labels off (the plan: our NumberLabel overlay draws them) or the
  // value axis hidden, the axis renderer still makes QQuickText items in
  // AutoText (two shown, empty: the axis titles; a pool of hidden ones). The
  // plain-text check, which each harness here ends with, skips them by their
  // parent's type while they are empty (mov/test/plain_text.hpp).
  for (const bool axis_visible : {true, false}) {
    mov::test::QuickHarness harness;
    static_cast<void>(mov::test::require_loaded(harness.load(
        QStringLiteral("MetOceanViewerTests"), QStringLiteral("GraphsProbe"),
        {{QStringLiteral("labelsShown"), false},
         {QStringLiteral("delegated"), false},
         {QStringLiteral("valueAxisVisible"), axis_visible}})));
    REQUIRE(harness.expose());
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.drive(3));
    INFO("value axis visible: " << axis_visible);
    QSet<QQuickItem*> seen;
    QList<QQuickItem*> items;
    mov::test::detail::collect_items(*harness.window().contentItem(), seen,
                                     items);
    int texts = 0;
    for (const QQuickItem* const item : std::as_const(items)) {
      if (mov::test::is_text_item(*item)) {
        ++texts;
        CHECK(item->property("text").toString().isEmpty());
        CHECK(item->property("textFormat").toInt() == Qt::AutoText);
      }
    }
    CHECK(texts > 0);
    CHECK(harness.non_plain_text().isEmpty());
  }
}

TEST_CASE("Qt Graphs' value labels through a NumberLabel delegate",
          "[graphs]") {
  // The alternative to our overlay: the labels themselves are NumberLabels
  // in plain text, but the axis renderer's own empty items remain.
  mov::test::QuickHarness harness;
  const QQuickItem& graphs = g::load_probe(harness, g::Labels::number_label);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(3));
  QStringList shown_labels;
  for (const QString& item : g::number_labels_under(graphs)) {
    shown_labels.push_back(item.section(u'"', 1, 1));
    CHECK(item.endsWith(u" PlainText"));
  }
  // In any order: the pool's order is Qt Graphs' business.
  QStringList expected{QStringLiteral("0.0"), QStringLiteral("2.0"),
                       QStringLiteral("4.0"), QStringLiteral("6.0"),
                       QStringLiteral("8.0"), QStringLiteral("10.0")};
  shown_labels.sort();
  expected.sort();
  CHECK(shown_labels == expected);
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
      harness.expect_non_plain_text();  // the labels, when shown
      // A pointer, not a reference: GCC 14's -Wdangling-reference.
      const QObject* const probe = &mov::test::require_loaded(
          harness.load(QStringLiteral("MetOceanViewerTests"),
                       QStringLiteral("GraphsStackProbe"),
                       {{QStringLiteral("labelsShown"), labels_shown},
                        {QStringLiteral("valueAxisVisible"), axis_visible}}));
      REQUIRE(harness.expose());
      g::FrameCounter frames{harness.window()};
      REQUIRE(frames.drive(3));
      INFO("value axis visible: " << axis_visible
                                  << ", labels shown: " << labels_shown);
      const QRectF upper = g::plot_area(*harness.find(QStringLiteral("upper")));
      const QRectF lower = g::plot_area(*harness.find(QStringLiteral("lower")));
      CHECK(upper == lower);
      const double left = margin_left + (axis_visible ? visible_axis : 0.0);
      const double pane_height = probe->property("height").toDouble() / 2.0;
      CHECK(upper ==
            QRectF{left, margin_top,
                   probe->property("width").toDouble() - left - margin_right,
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
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  auto* const line =
      qobject_cast<QLineSeries*>(&g::add_line(graphs, harness.root()));
  REQUIRE(line != nullptr);
  line->replace(g::flat_line(2.0));
  REQUIRE(frames.drive(2));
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
  // parent in JavaScript is JavaScript's: the collector deletes it, and its
  // destructor (~QAbstractSeries) removes it from the view, so the line
  // silently disappears from the chart (nothing dangles). With the
  // GraphsView as its parent, or set to CppOwnership, it survives. A line
  // made by QQmlComponent::create in C++ is C++'s, with no parent. Parenting
  // lines to the view, as the feeder will, is safe: ~QGraphsView removes
  // each series before its own members go.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  const auto add = [&graphs](QObject* line) {
    REQUIRE(
        QMetaObject::invokeMethod(&graphs, "addSeries", Q_ARG(QObject*, line)));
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

  REQUIRE(series_count(graphs) == 4);
  collect_garbage(harness);
  // The hazard still exists (the chart does not depend on it: it never
  // makes unparented lines in JavaScript); a lazier collector in a later
  // Qt only reports here.
  CHECK_NOFAIL(unparented.isNull());
  CHECK(series_count(graphs) == (unparented.isNull() ? 3 : 4));
  CHECK_FALSE(parented.isNull());
  CHECK_FALSE(cpp_owned.isNull());
  CHECK_FALSE(from_cpp.isNull());

  REQUIRE(QMetaObject::invokeMethod(&graphs, "removeSeries",
                                    Q_ARG(QObject*, from_cpp.data())));
  REQUIRE(frames.drive(2));
  REQUIRE_FALSE(from_cpp.isNull());
  CHECK(from_cpp->parent() == nullptr);
}

TEST_CASE("A grab right after replace() shows the refill", "[graphs]") {
  // P5. Qt Graphs draws every XY series as a ShapePath of one QQuickShape,
  // which the test can reach (a child item of the GraphsView, read through
  // its properties). The shape is not asynchronous and its status is Ready
  // after a frame. A grabWindow() right after replace() (which polishes,
  // syncs and renders on its own) shows the new points: Qt Graphs updates
  // the shape in the sync that follows replace(), not later. That the next
  // frame on screen shows them too is inferred from that (asynchronous is
  // false), not observed. grabToImage (item 3, a note only: PNG export
  // paints its own image) at twice the size renders the new points too.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  QXYSeries& line = g::add_line(graphs, harness.root());
  line.replace(g::flat_line(2.0));
  REQUIRE(frames.drive(2));
  const auto color = harness.root().property("lineColor").value<QColor>();
  const QPointF low = g::to_pixel(graphs, 500.0, 2.0);
  const QPointF high = g::to_pixel(graphs, 500.0, 8.0);

  const QList<QQuickItem*> shapes = g::shapes_under(graphs);
  REQUIRE(shapes.size() == 1);
  const QQuickItem& shape = *shapes.front();
  INFO("renderer: "
       << g::enum_key(shape, "RendererType", "rendererType").toStdString());
  CHECK_FALSE(shape.property("asynchronous").toBool());
  CHECK(g::enum_key(shape, "Status", "status") == u"Ready");

  line.replace(g::flat_line(8.0));
  const QImage next = harness.window().grabWindow();
  CHECK(g::shows(next, high, color));
  CHECK_FALSE(g::shows(next, low, color));

  line.replace(g::flat_line(2.0));
  const QSize doubled = (graphs.size() * 2.0).toSize();
  const QSharedPointer<QQuickItemGrabResult> grab = graphs.grabToImage(doubled);
  REQUIRE(grab);
  bool ready = false;
  QObject::connect(grab.data(), &QQuickItemGrabResult::ready, grab.data(),
                   [&ready] { ready = true; });
  REQUIRE(mov::test::drive_until([&ready] { return ready; }, 10s));
  const QImage grabbed = grab->image();
  // targetSize is in logical pixels: the image has the window's ratio.
  CHECK(grabbed.deviceIndependentSize().toSize() == doubled);
  const double scale = grabbed.width() / graphs.width();
  CHECK(g::shows(grabbed, low, color, scale));
  CHECK_FALSE(g::shows(grabbed, high, color, scale));
}

TEST_CASE("An emptied line leaves a ghost", "[graphs]") {
  // P11 (found in C16; a Qt Graphs defect). Each polish hands out the shape
  // paths by counting the lines that have points, and empties the path a
  // pointless line had last. So when a line before the last is emptied, those
  // after it move up a path, and the last path keeps what it drew. The feeder
  // keeps its empty lines behind the filled ones, where they empty their own
  // path. It also gives each line a zValue of its own: the view sorts its
  // lines by it on every polish, with std::sort, which does not keep the
  // order of equal ones.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  QXYSeries& first = g::add_line(graphs, harness.root());
  QXYSeries& last = g::add_line(graphs, harness.root());
  first.replace(g::flat_line(2.0));
  last.replace(g::flat_line(8.0));
  REQUIRE(frames.drive(2));
  const auto color = harness.root().property("lineColor").value<QColor>();
  const auto drawn_at = [&](double value) {
    return g::shows(harness.window().grabWindow(),
                    g::to_pixel(graphs, 500.0, value), color);
  };

  SECTION("before a filled one") {
    first.clear();
    last.replace(g::flat_line(5.0));
    REQUIRE(frames.drive(2));
    CHECK(drawn_at(5.0));
    CHECK_FALSE(drawn_at(2.0));
    CHECK(drawn_at(8.0));  // where the last line was
  }
  SECTION("not behind the filled ones") {
    last.clear();
    first.replace(g::flat_line(5.0));
    REQUIRE(frames.drive(2));
    CHECK(drawn_at(5.0));
    CHECK_FALSE(drawn_at(2.0));
    CHECK_FALSE(drawn_at(8.0));
  }
}

TEST_CASE("A line's new color waits for another change", "[graphs]") {
  // P12 (found in C16; a Qt Graphs defect). setColor() is the one setter of a
  // line that does not emit QAbstractSeries::update, which the view redraws
  // on. The feeder emits it itself, or a new theme would leave the old colors.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  QXYSeries& line = g::add_line(graphs, harness.root());
  line.replace(g::flat_line(5.0));
  REQUIRE(frames.drive(2));
  const auto drawn_in = [&](const QColor& color) {
    return g::shows(harness.window().grabWindow(),
                    g::to_pixel(graphs, 500.0, 5.0), color);
  };
  const QColor before = line.color();
  const QColor after{Qt::magenta};
  REQUIRE(drawn_in(before));
  line.setColor(after);
  CHECK(drawn_in(before));
  Q_EMIT line.update();
  CHECK(drawn_in(after));
}

TEST_CASE("A ScatterSeries makes one item per point", "[graphs]") {
  // P6. Without a pointDelegate, each marker is still a QQuickItem: markers
  // cannot be a ScatterSeries over many points.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  auto* const component =
      harness.root().property("scatterComponent").value<QQmlComponent*>();
  REQUIRE(component != nullptr);
  QObject* const scatter = component->create(qmlContext(&graphs));
  REQUIRE(scatter != nullptr);
  scatter->setParent(&graphs);
  REQUIRE(QMetaObject::invokeMethod(&graphs, "addSeries",
                                    Q_ARG(QObject*, scatter)));
  REQUIRE(frames.drive(2));
  const qsizetype before = graphs.findChildren<QQuickItem*>().size();
  constexpr qsizetype markers = 200;
  QList<QPointF> points;
  for (qsizetype i = 0; i < markers; ++i) {
    points.push_back(QPointF{5.0 * static_cast<double>(i), 2.0});
  }
  qobject_cast<QXYSeries*>(scatter)->replace(points);
  REQUIRE(frames.drive(3));
  CHECK(graphs.findChildren<QQuickItem*>().size() - before == markers);
}

TEST_CASE("A dashed line 1.5 px wide renders as set", "[graphs]") {
  // P10 on Mesa (the owner's GPUs: GH1). The width: the line's coverage
  // summed down a column inside a dash is 1.5 logical px (1 or 2 would be
  // out of reach), wherever the line falls between rows. dashPattern is in
  // line widths, as QPen's: [4, 3] at width 1.5 repeats every 10.5 px, and
  // with square caps (each dash longer by a width, its gap shorter) the
  // dashes are 7.5 px. Measured in logical px, so at any device pixel ratio.
  mov::test::QuickHarness harness;
  QQuickItem& graphs = g::load_probe(harness);
  g::FrameCounter frames{harness.window()};
  REQUIRE(frames.drive(2));
  auto* const line =
      qobject_cast<QLineSeries*>(&g::add_line(graphs, harness.root()));
  REQUIRE(line != nullptr);
  constexpr double width = 1.5;
  line->setStrokeStyle(QLineSeries::StrokeStyle::DashLine);
  line->setDashPattern({4.0, 3.0});
  line->setWidth(width);
  line->replace(g::flat_line(5.0));
  REQUIRE(frames.drive(3));
  const QImage image = harness.window().grabWindow();
  const double dpr = image.devicePixelRatio();
  const QRectF plot = g::plot_area(graphs);
  const int row = static_cast<int>(g::to_pixel(graphs, 0.0, 5.0).y() * dpr);
  const int reach = static_cast<int>(std::ceil(4.0 * dpr));
  // Coverage from the red channel, which differs most between the line and
  // the background.
  const int background =
      harness.root().property("backgroundColor").value<QColor>().red();
  const int ink = line->color().red();
  REQUIRE(background - ink > 100);
  // The line's coverage summed down device column `x`, in logical px.
  const auto coverage = [&](int x) {
    double sum = 0.0;
    for (int y = row - reach; y <= row + reach; ++y) {
      const int red = image.pixelColor(x, y).red();
      sum += std::clamp(static_cast<double>(background - red) /
                            static_cast<double>(background - ink),
                        0.0, 1.0);
    }
    return sum / dpr;
  };

  // Along the line: its dashes and gaps, a column in a dash where it
  // carries more than half the line's width.
  struct Run {
    bool dash;
    int first;  // device px
    int length;
  };
  std::vector<Run> runs;
  const int first_x = static_cast<int>(plot.x() * dpr) + 2;
  const int last_x = static_cast<int>(plot.right() * dpr) - 2;
  for (int x = first_x; x < last_x; ++x) {
    const bool dash = coverage(x) > width / 2.0;
    if (runs.empty() or runs.back().dash != dash) {
      runs.push_back(Run{.dash = dash, .first = x, .length = 0});
    }
    ++runs.back().length;
  }
  // The first and last runs may be cut by the plot's edges.
  REQUIRE(runs.size() > 10);
  const std::vector<Run> whole{runs.begin() + 1, runs.end() - 1};

  // Across the line, in the middle of a dash.
  const Run& dash = whole.front().dash ? whole[0] : whole[1];
  const int middle = dash.first + dash.length / 2;
  INFO("coverage at x " << middle << ": " << coverage(middle) << " px");
  CHECK(std::abs(coverage(middle) - width) <= 0.25);

  for (std::size_t i = 0; i + 1 < whole.size(); ++i) {
    const double length = whole[i].length / dpr;
    const double period = (whole[i].length + whole[i + 1].length) / dpr;
    INFO((whole[i].dash ? "dash " : "gap ")
         << i << ": " << length << " px, with the next run " << period
         << " px");
    CHECK(std::abs(period - 7.0 * width) <= 1.0);
    if (whole[i].dash) {
      CHECK(std::abs(length - 5.0 * width) <= 1.0);
    }
  }
}

namespace {

// The process's resident memory in KiB (Linux; 0 elsewhere). An RSS delta
// is malloc-arena noise below a few MB; heaptrack on the benchmark is the
// measurement of P1's memory.
long resident_kib() {
#if defined(__linux__)
  std::ifstream statm{"/proc/self/statm"};
  long pages = 0;
  long resident = 0;
  statm >> pages >> resident;
  return resident * (sysconf(_SC_PAGESIZE) / 1024);
#else
  return 0;
#endif
}

double elapsed_ms(const QElapsedTimer& timer) {
  return static_cast<double>(timer.nsecsElapsed()) / 1e6;
}

double ms(std::int64_t ns) { return static_cast<double>(ns) / 1e6; }

struct RefillCost {
  double replace_p50_ms;
  double replace_p95_ms;
  // From the refill's start to the second frame's swap (as the GUI thread
  // hears of it; FrameCounter asks for the next frame at each swap).
  double second_frame_p50_ms;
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
    const std::int64_t start_ns = frames.now_ns();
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
    REQUIRE(frames.drive(2));
    frame_ms.push_back(ms(frames.last_swap_ns() - start_ns));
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
  for (const qsizetype count : {1, 8, 32, 128, 256, 512}) {
    mov::test::QuickHarness harness;
    QQuickItem& graphs = g::load_probe(harness);
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.drive(2));
    std::vector<QXYSeries*> lines;
    lines.reserve(static_cast<std::size_t>(count));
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
    QQuickItem& graphs = g::load_probe(harness);
    g::FrameCounter frames{harness.window()};
    REQUIRE(frames.drive(2));
    const long before_kib = resident_kib();
    QElapsedTimer adding;
    adding.start();
    for (int i = 0; i < idle; ++i) {
      static_cast<void>(g::add_line(graphs, harness.root()));
    }
    const double add_ms = elapsed_ms(adding);
    REQUIRE(frames.drive(2));
    const long idle_kib = resident_kib() - before_kib;
    std::vector<QXYSeries*> active;
    active.reserve(5);
    for (int i = 0; i < 5; ++i) {
      active.push_back(&g::add_line(graphs, harness.root()));
    }
    const RefillCost cost = measure_refills(frames, active, 1600);
    // Swap to swap over 21 unchanged frames, each asked for as the one
    // before is heard of (no poll in between).
    REQUIRE(frames.drive(1));
    const std::int64_t first_ns = frames.last_swap_ns();
    constexpr int unchanged = 21;
    REQUIRE(frames.drive(unchanged));
    const double unchanged_mean_ms =
        ms(frames.last_swap_ns() - first_ns) / unchanged;
    std::cout << idle << " idle lines (added in " << add_ms << " ms, "
              << idle_kib
              << " KiB), 5 active of 1600 points: unchanged frame mean "
              << unchanged_mean_ms << " ms;";
    print(cost);
  }
}
