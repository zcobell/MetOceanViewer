// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The changes that fade a picture of the old view out over the new one
// (src/ui/qml/chart/FadingSnapshot.qml; docs/chart-design.md §7.1), and the
// lines that draw in, as pixels. On the GPU renderer: the software one takes no
// such picture. The clock of the animations is the test's.

#include <QColor>
#include <QImage>
#include <QMetaObject>
#include <QQmlExpression>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "expanded_chart_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/test/design.hpp"
#include "mov/test/manual_animation.hpp"
#include "mov/test/qt_drive.hpp"

namespace app = mov::app;
using mov::test::item_named;
using mov::test::ManualAnimation;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::whole_gauge;
using mov::test::expanded_chart::ExpandedRig;
using namespace std::chrono_literals;

namespace {

/// Whether a line is drawn in the columns of `image` from `begin` to `end`,
/// shares of the `plot`'s width.
bool has_line(const QImage& image, const QRectF& plot, double begin, double end,
              const QColor& color) {
  const double ratio = image.devicePixelRatio();
  const auto x = [&](double share) {
    return static_cast<int>((plot.left() + (share * plot.width())) * ratio);
  };
  for (int column = x(begin); column < x(end); ++column) {
    for (int row = static_cast<int>(plot.top() * ratio);
         row < static_cast<int>(plot.bottom() * ratio); ++row) {
      if (image.pixelColor(column, row) == color) {
        return true;
      }
    }
  }
  return false;
}

/// Presses the segment `index` of the dialog's control `name`.
void press_segment(ExpandedRig& rig, const char* name, int index) {
  REQUIRE(QMetaObject::invokeMethod(item_named(rig.harness(), name),
                                    "activated", Q_ARG(int, index)));
}

/// Checks that `picture` shows something, and stands outside it. Inside, it is
/// drawn into its own texture while that is read: OpenGL shows nothing of that,
/// Metal a pink box.
void check_outside_its_source(const QQuickItem& picture) {
  const auto* const source =
      picture.property("sourceItem").value<QQuickItem*>();
  REQUIRE(source != nullptr);
  CHECK_FALSE(source->isAncestorOf(&picture));
}

}  // namespace

TEST_CASE("Halfway a new line is drawn up to its edge and no further",
          "[ui][chart_motion]") {
  ManualAnimation clock;
  ChartViewRig rig{whole_gauge()};
  rig.harness().set_motion(true);
  rig.chart().set_content(whole_gauge().with_debut(rig.chart().new_debut()),
                          app::Reset{});
  rig.settle();
  clock.pass(400ms);
  const double share =
      rig.all("seriesReveal").front()->width() / rig.plot(0).width();
  REQUIRE(share > 0.4);
  REQUIRE(share < 0.8);
  const auto line = mov::test::design_tokens(rig.harness())
                        .property("observed")
                        .value<QColor>();
  REQUIRE(line.isValid());
  const QImage image = rig.grab();
  CHECK(has_line(image, rig.plot(0), share - 0.1, share - 0.02, line));
  CHECK_FALSE(has_line(image, rig.plot(0), share + 0.01, 0.98, line));
}

TEST_CASE("Chart and table change over under a picture that fades",
          "[ui][chart_motion]") {
  ManualAnimation clock;
  ExpandedRig rig{whole_gauge()};
  rig.open();
  rig.harness().set_motion(true);
  const QQuickItem& picture = *item_named(rig.harness(), "viewSnapshot");
  const auto table_shows = [&rig] {
    return not rig.shown("chartTable").isEmpty();
  };

  press_segment(rig, "chartOrTable", 1);
  // The next frame takes the picture, and then the change is made.
  REQUIRE(mov::test::drive_until(
      [&] {
        static_cast<void>(rig.grab());
        return table_shows();
      },
      5s));
  CHECK(picture.isVisible());
  CHECK(picture.opacity() == 1.0);
  check_outside_its_source(picture);
  clock.pass(60ms);
  CHECK(picture.opacity() > 0.0);
  CHECK(picture.opacity() < 0.5);

  // Back on the way: from the table as it is.
  press_segment(rig, "chartOrTable", 0);
  REQUIRE(mov::test::drive_until(
      [&] {
        static_cast<void>(rig.grab());
        return not table_shows();
      },
      5s));
  clock.pass(130ms);
  CHECK_FALSE(picture.isVisible());
}

TEST_CASE("Two changes in one turn are both made", "[ui][chart_motion]") {
  const ManualAnimation clock;
  ExpandedRig rig{mov::test::expanded_chart::compared_gauges(2)};
  rig.open();
  rig.harness().set_motion(true);
  press_segment(rig, "layoutControl", 1);
  press_segment(rig, "chartOrTable", 1);
  // The second one makes the first at once.
  CHECK(rig.surface().stacked());
  REQUIRE(mov::test::drive_until(
      [&] {
        static_cast<void>(rig.grab());
        return not rig.shown("chartTable").isEmpty();
      },
      5s));
}

TEST_CASE("The picture of the plots is not in itself", "[ui][chart_motion]") {
  const ManualAnimation clock;
  ChartViewRig rig{whole_gauge()};
  rig.harness().set_motion(true);
  const char* const change = GENERATE("changeView", "dropPane");
  CAPTURE(change);
  QQmlExpression begin{qmlContext(&rig.view()), &rig.view(),
                       QStringLiteral("%1(() => {})").arg(change)};
  begin.evaluate();
  REQUIRE_FALSE(begin.hasError());
  const QQuickItem& picture = *item_named(rig.harness(), "plotsSnapshot");
  REQUIRE(picture.isVisible());
  check_outside_its_source(picture);
}
