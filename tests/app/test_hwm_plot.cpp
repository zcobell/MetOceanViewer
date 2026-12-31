// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The scatter plot of a layer of high-water marks: its words and lines, the
// settings that the layer keeps, its discs, the walk from mark to mark, and
// the mark that the map and the plot point at together.

#include <QList>
#include <QLocale>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "../core/hwm_fixture.hpp"
#include "catalog_test_support.hpp"
#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/hover.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/hwm_plot_words.hpp"
#include "mov/app/hwm_walk.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"

namespace {

using Catch::Matchers::WithinAbs;
using mov::app::Hover;
using mov::app::HwmPlotPanel;
using mov::app::HwmStatistic;
using mov::app::LayerKey;
using mov::test::app::add_marks;
using mov::test::app::metres;
using mov::test::app::observed_mark;
using mov::test::app::PointerRig;
using mov::test::app::spread_marks;
using Step = HwmPlotPanel::Step;
namespace core = mov::core;
namespace view = mov::view;

/// The map's objects, a layer of marks and its plot.
struct Rig : PointerRig {
  explicit Rig(std::vector<core::HighWaterMark> of = spread_marks())
      : id{add_marks(projects, QStringLiteral("Ivan"), std::move(of))} {}

  [[nodiscard]] view::HwmRef ref(std::uint32_t i) const {
    return {.layer = id, .mark = i};
  }
  /// The value of the statistic named `label`.
  [[nodiscard]] QString statistic(const QString& label) const {
    const QList<HwmStatistic> rows = plot.statistics();
    const auto found = std::ranges::find(rows, label, &HwmStatistic::label);
    REQUIRE(found != rows.end());
    return found->value;
  }
  [[nodiscard]] bool has_statistic(const QString& label) const {
    return std::ranges::contains(plot.statistics(), label,
                                 &HwmStatistic::label);
  }
  /// Shows the plot 100 pixels wide: a pixel is a hundredth of its side.
  mov::app::HwmPlotSurface& open() {
    plot.open(id);
    plot.card()->setActive(true);
    plot.card()->setSide(100);
    return *plot.card();
  }
  [[nodiscard]] const view::HwmPlotSettings& settings_of_layer() const {
    return marks_of(*projects.find(id))->plot_settings();
  }

  HwmPlotPanel plot{projects, selection, hover, time};
  view::LayerId id;
};

[[nodiscard]] qsizetype discs_in(const mov::app::HwmPlotSurface& surface) {
  const auto discs = surface.discs();
  return std::accumulate(
      discs.begin(), discs.end(), qsizetype{0},
      [](qsizetype n, const auto& c) { return n + c.centers.size(); });
}

}  // namespace

// ---- Hover ----

TEST_CASE("what is pointed at last is hovered, and only who pointed ends it",
          "[app][hover]") {
  PointerRig rig;
  int changes = 0;
  QObject::connect(&rig.hover, &Hover::changed, [&changes] { ++changes; });
  const view::Selected in_plot =
      view::HwmRef{.layer = view::LayerId{1}, .mark = 3};
  const view::Selected on_map =
      view::HwmRef{.layer = view::LayerId{1}, .mark = 4};

  rig.hover.point(Hover::By::plot, in_plot);
  CHECK(rig.hover.current() == in_plot);
  // The pointer leaves the map, under a walk through the plot.
  rig.hover.point(Hover::By::map, std::nullopt);
  CHECK(rig.hover.current() == in_plot);
  CHECK(changes == 1);

  rig.hover.point(Hover::By::map, on_map);
  CHECK(rig.hover.current() == on_map);
  rig.hover.point(Hover::By::plot, std::nullopt);
  CHECK(rig.hover.current() == on_map);
  rig.hover.point(Hover::By::map, std::nullopt);
  CHECK_FALSE(rig.hover.current());
  CHECK(changes == 3);
}

TEST_CASE("what one no longer points at, the other still does",
          "[app][hover]") {
  PointerRig rig;
  const view::Selected in_plot =
      view::HwmRef{.layer = view::LayerId{1}, .mark = 3};
  const view::Selected on_map =
      view::HwmRef{.layer = view::LayerId{1}, .mark = 4};
  // The pointer rests on the map, over a walk through the plot and after it.
  rig.hover.point(Hover::By::map, on_map);
  rig.hover.point(Hover::By::plot, in_plot);
  CHECK(rig.hover.current() == in_plot);
  rig.hover.point(Hover::By::plot, std::nullopt);
  CHECK(rig.hover.current() == on_map);

  // And the other way round.
  rig.hover.point(Hover::By::plot, in_plot);
  rig.hover.point(Hover::By::map, std::nullopt);
  CHECK(rig.hover.current() == in_plot);
  rig.hover.point(Hover::By::map, on_map);
  rig.hover.point(Hover::By::map, std::nullopt);
  CHECK(rig.hover.current() == in_plot);
  rig.hover.point(Hover::By::plot, std::nullopt);
  CHECK_FALSE(rig.hover.current());
}

// ---- The words ----

TEST_CASE("the equation has no minus before a zero", "[app][hwm_plot]") {
  const auto equation = [](double intercept) {
    return mov::app::hwm_plot_words::equation(
        QLocale{},
        core::LinearFit{
            core::Free{.slope = 1.1, .intercept = metres(intercept)}},
        core::LengthUnit::meter);
  };
  CHECK(equation(-0.004) == QStringLiteral("y = 1.10 x + 0.00"));
  CHECK(equation(0.004) == QStringLiteral("y = 1.10 x + 0.00"));
  CHECK(equation(-0.33) == QStringLiteral("y = 1.10 x − 0.33"));
}

TEST_CASE("the plot tells the layer, its statistics and the regression",
          "[app][hwm_plot]") {
  Rig rig;
  CHECK_FALSE(rig.plot.active());
  CHECK(rig.plot.title().isEmpty());

  rig.plot.open(rig.id);
  CHECK(rig.plot.active());
  CHECK(rig.plot.layer() == LayerKey{rig.id});
  CHECK(rig.plot.title() == "Ivan");
  CHECK(rig.plot.facts() == QStringLiteral("5 marks · 1 dry"));
  CHECK(rig.plot.unit() == "m");
  CHECK(rig.statistic("Marks") == "5");
  CHECK(rig.statistic("Wet in the model") == "4");
  CHECK(rig.statistic("Dry, left out") == "1");
  // (1.5 + 3.6 + 9.6 + 24.5) / (1 + 4 + 9 + 25)
  CHECK(rig.statistic("Slope") == "1.01");
  CHECK(rig.statistic("Intercept") == "0");
  CHECK(rig.statistic("Average error") == QStringLiteral("+0.10 m"));
  CHECK(rig.plot.keys().regression == QStringLiteral("Regression, y = 1.01 x"));
  CHECK(rig.plot.problem().isEmpty());
  CHECK(rig.plot.description() ==
        QStringLiteral("5 marks · 1 dry. Regression, y = 1.01 x"));
  CHECK(rig.plot.legend().size() == 9);

  rig.plot.close();
  CHECK_FALSE(rig.plot.active());
  CHECK(rig.plot.statistics().isEmpty());
}

TEST_CASE("the plot and the command line give equal numbers",
          "[app][hwm_plot]") {
  // What `metocean-data hwm-stats` writes of the same file.
  const QStringList lines =
      QString::fromStdString(
          mov::test::read_bytes(mov::test::fixture("cli/hwm_basic_m.txt")))
          .split('\n');
  const auto number_after = [&lines](const QString& label) {
    const auto line = std::ranges::find_if(
        lines,
        [&label](const QString& text) { return text.startsWith(label); });
    REQUIRE(line != lines.end());
    return line->sliced(label.size())
        .simplified()
        .section(' ', 0, 0)
        .toDouble();
  };
  const auto rounded = [](double value) {
    return QLocale{}.toString(value, 'f', 2);
  };
  Rig rig{mov::test::load_hwm_csv("hwm_basic.csv", core::LengthUnit::meter)};
  rig.plot.open(rig.id);
  CHECK(rig.statistic("Marks") == "8");
  CHECK(rig.statistic("Dry, left out") == "2");
  CHECK(rig.statistic("Slope") ==
        rounded(number_after("Regression Line Slope:")));
  CHECK(rig.statistic("Intercept") == "0");
  CHECK(rig.statistic(QStringLiteral("R², about zero")) ==
        rounded(number_after("R2, about zero:")));
  CHECK(rig.statistic("Average error") ==
        QStringLiteral("+%1 m").arg(rounded(number_after("Mean Error:"))));
  CHECK(rig.statistic(QStringLiteral("Std. deviation, σ")) ==
        rounded(number_after("Standard Deviation:")) + " m");
}

TEST_CASE("without a regression the plot says why", "[app][hwm_plot]") {
  const auto problem = [](std::vector<core::HighWaterMark> marks,
                          bool through_zero) {
    Rig rig{std::move(marks)};
    rig.plot.open(rig.id);
    rig.plot.setThroughZero(through_zero);
    CHECK(rig.plot.keys().regression.isEmpty() ==
          not rig.plot.problem().isEmpty());
    CHECK(rig.plot.description().contains(rig.plot.problem()));
    CHECK(rig.statistic("Marks") != "");
    return rig.plot.problem();
  };
  const auto dry = observed_mark(2.0, std::nullopt);
  CHECK(problem({dry, dry, dry}, true) == "All 3 marks are dry");
  CHECK(problem({dry}, false) == "The only mark is dry");
  CHECK(problem({observed_mark(2.0, 2.5), dry}, false) ==
        "One wet mark: no regression");
  CHECK(problem({observed_mark(2.0, 2.5), dry}, true).isEmpty());
  CHECK(problem({observed_mark(2.0, 2.5), observed_mark(2.0, 3.0)}, false) ==
        "All observed heights are equal: no regression");
  CHECK(problem({observed_mark(2.0, 2.5), observed_mark(2.0, 3.0)}, true)
            .isEmpty());
  CHECK(problem({observed_mark(0.0, 2.5), observed_mark(0.0, 3.0)}, true) ==
        "All observed heights are zero: no regression");
}

TEST_CASE("one wet mark has a slope through zero and no R²",
          "[app][hwm_plot]") {
  Rig rig{{observed_mark(2.0, 2.5)}};
  rig.plot.open(rig.id);
  CHECK(rig.statistic("Slope") == "1.25");
  CHECK(rig.statistic(QStringLiteral("R², about zero")) == "Not defined");
  CHECK(rig.statistic(QStringLiteral("Std. deviation, σ")) == "Not defined");
  CHECK(rig.plot.lines().band.isEmpty());
}

TEST_CASE("a plot without a wet mark has no axes and no discs",
          "[app][hwm_plot]") {
  Rig rig{{observed_mark(2.0, std::nullopt)}};
  const auto& surface = rig.open();
  CHECK_FALSE(rig.plot.lines().plotted);
  CHECK(rig.plot.lines().ticks.isEmpty());
  CHECK(discs_in(surface) == 0);
  rig.plot.step(Step::Right);
  CHECK_FALSE(rig.hover.current());
}

// ---- The settings ----

TEST_CASE("the layer keeps how it is plotted", "[app][hwm_plot]") {
  Rig rig;
  const view::LayerId other =
      add_marks(rig.projects, QStringLiteral("Other"), spread_marks());
  rig.plot.open(rig.id);
  CHECK(rig.plot.throughZero());
  CHECK(rig.plot.band() == 2);
  CHECK(rig.plot.lines().band_upper.size() == 2);
  CHECK(rig.plot.lines().band_lower.size() == 2);

  CHECK(rig.has_statistic(QStringLiteral("R², about zero")));
  CHECK_FALSE(rig.has_statistic(QStringLiteral("R²")));

  rig.plot.setThroughZero(false);
  CHECK(rig.plot.keys().regression ==
        QStringLiteral("Regression, y = 0.90 x + 0.38"));
  CHECK(rig.statistic("Intercept") == "0.38 m");
  CHECK_FALSE(rig.has_statistic(QStringLiteral("R², about zero")));
  CHECK(rig.has_statistic(QStringLiteral("R²")));
  rig.plot.setBand(3);
  CHECK(rig.plot.band() == 3);
  CHECK(rig.settings_of_layer() ==
        view::HwmPlotSettings{.intercept = core::Intercept::free,
                              .band = core::MarkBand::three});
  rig.plot.setBand(0);
  CHECK(rig.plot.lines().band.isEmpty());
  CHECK(rig.plot.lines().band_upper.isEmpty());
  CHECK_FALSE(rig.settings_of_layer().band);

  rig.plot.open(other);
  CHECK(rig.plot.throughZero());
  CHECK(rig.plot.band() == 2);
  rig.plot.open(rig.id);
  CHECK_FALSE(rig.plot.throughZero());
  CHECK(rig.plot.band() == 0);
}

TEST_CASE("other units are other words, and no other class",
          "[app][hwm_plot]") {
  Rig rig;
  const auto& surface = rig.open();
  const auto discs = surface.discs();
  const auto count_of = [](const auto& classes) {
    QList<qsizetype> out;
    std::ranges::transform(classes, std::back_inserter(out),
                           [](const auto& c) { return c.centers.size(); });
    return out;
  };
  const QString slope = rig.statistic("Slope");
  rig.projects.set_units(core::UnitSystem::english);
  CHECK(rig.plot.unit() == "ft");
  CHECK(rig.statistic("Average error") == QStringLiteral("+0.33 ft"));
  CHECK(rig.statistic("Slope") == slope);
  CHECK(count_of(surface.discs()) == count_of(discs));
}

// ---- The discs ----

TEST_CASE("the discs lie where their heights are, large errors on top",
          "[app][hwm_plot]") {
  Rig rig;
  rig.plot.open(rig.id);
  // Nobody looks: nothing is placed.
  rig.plot.card()->setSide(100);
  CHECK(discs_in(*rig.plot.card()) == 0);
  const auto& surface = rig.open();
  CHECK(discs_in(surface) == 4);

  const auto lines = rig.plot.lines();
  CHECK(lines.ticks.front().share == 0.0);
  CHECK(lines.ticks.front().text == "0");
  CHECK(lines.ticks.back().share == 1.0);
  CHECK(lines.ticks.back().text == "5");
  const auto discs = surface.discs();
  REQUIRE(discs.size() == 8);
  CHECK(discs.front().hwm_class.ramp() == 3);
  CHECK(discs.back().hwm_class.ramp() == 7);
  // Errors of −0.2 and −0.1 m, in the order of the file.
  CHECK(discs.front().centers == QList<QPointF>{{40, 64}, {100, 2}});

  rig.plot.card()->setActive(false);
  CHECK(discs_in(surface) == 0);
}

TEST_CASE("other classes move the map, the plot and the legend in one turn",
          "[app][hwm_plot]") {
  Rig rig;
  const auto& surface = rig.open();
  const auto counts = [&rig] {
    QStringList out;
    std::ranges::transform(rig.plot.legend(), std::back_inserter(out),
                           &mov::app::HwmLegendRow::count);
    return out;
  };
  const QStringList before = counts();
  const QString map = rig.projects.hwmGeoJson();
  const auto classes = core::ErrorClasses::make(
                           {metres(-3), metres(-2), metres(-1), metres(-0.15),
                            metres(0.1), metres(0.3), metres(3)})
                           .value();
  rig.projects.set_classes(rig.id, classes);
  // Not before they are sorted.
  CHECK(counts() == before);
  rig.projects.set_payload(
      mov::app::sort_marks(*marks_of(*rig.projects.find(rig.id))->data(),
                           classes)
          .value());
  // No event has run since.
  CHECK(rig.projects.hwmGeoJson() != map);
  CHECK(counts() == QStringList{"0", "0", "0", "1", "1", "1", "1", "0", "1"});
  const auto discs = surface.discs();
  const auto top = std::ranges::find(
      discs, 6, [](const auto& c) { return c.hwm_class.ramp(); });
  REQUIRE(top != discs.end());
  CHECK(top->centers == QList<QPointF>{{20, 70}});
}

// ---- The marks ----

TEST_CASE("the mark under the pointer is ringed on the map too",
          "[app][hwm_plot]") {
  Rig rig;
  auto& surface = rig.open();
  // Mark 1 (observed 1.0, modeled 1.5) is at (20, 70).
  rig.plot.pointAt(&surface, 23, 72);
  CHECK(rig.hover.current() == view::Selected{rig.ref(0)});
  const auto pointed = rig.plot.pointed();
  CHECK(pointed.shown);
  CHECK(pointed.name == "Mark 1");
  CHECK(pointed.observed == "1.00 m");
  CHECK(pointed.modeled == "1.50 m");
  CHECK(pointed.error == "+0.50 m");
  CHECK_THAT(pointed.at.x(), WithinAbs(0.2, 1e-12));
  CHECK_THAT(pointed.at.y(), WithinAbs(0.7, 1e-12));
  CHECK(rig.marks.hovered().name == QStringLiteral("Mark 1 · +0.50 m"));

  rig.plot.pointAt(&surface, 50, 5);
  CHECK_FALSE(rig.plot.pointed().shown);
  CHECK_FALSE(rig.marks.hovered().shown);
}

TEST_CASE("a mark hovered on the map is ringed in the plot, a dry one not",
          "[app][hwm_plot]") {
  Rig rig;
  rig.plot.open(rig.id);
  rig.hover.point(Hover::By::map, rig.ref(1));
  CHECK(rig.plot.pointed().name == "Mark 2");
  rig.hover.point(Hover::By::map, rig.ref(2));
  CHECK_FALSE(rig.plot.pointed().shown);
  // Another layer's.
  const view::LayerId other =
      add_marks(rig.projects, QStringLiteral("Other"), spread_marks());
  rig.hover.point(Hover::By::map, view::HwmRef{.layer = other, .mark = 1});
  CHECK_FALSE(rig.plot.pointed().shown);
}

TEST_CASE("the keys walk the marks, and are read out once they rest",
          "[app][hwm_plot]") {
  Rig rig;
  rig.open();
  QStringList read;
  QObject::connect(&rig.plot, &HwmPlotPanel::announced,
                   [&read](const QString& text) { read += text; });
  const auto name_after = [&rig](Step step) {
    rig.plot.step(step);
    return rig.plot.pointed().name;
  };
  // By the observed height, past the dry one.
  CHECK(name_after(Step::Right) == "Mark 1");
  CHECK(name_after(Step::Right) == "Mark 2");
  CHECK(name_after(Step::Right) == "Mark 4");
  CHECK(read.isEmpty());
  rig.time.advance(HwmPlotPanel::announce_time);
  CHECK(read == QStringList{QStringLiteral(
                    "Mark 4, observed 3.00 m, modeled 3.20 m, error +0.20 m")});
  CHECK(name_after(Step::Last) == "Mark 5");
  CHECK(name_after(Step::First) == "Mark 1");
  CHECK(name_after(Step::Up) == "Mark 2");
  CHECK(name_after(Step::Down) == "Mark 1");
  CHECK(name_after(Step::Left) == "Mark 1");

  // Nothing is read out of a walk that has ended.
  CHECK(rig.plot.stopPointing());
  CHECK_FALSE(rig.plot.stopPointing());
  rig.time.advance(HwmPlotPanel::announce_time);
  CHECK(read.size() == 1);
}

TEST_CASE("the keys act on the plot's own mark, not on the pointer's",
          "[app][hwm_plot]") {
  Rig rig;
  rig.open();
  QStringList read;
  QObject::connect(&rig.plot, &HwmPlotPanel::announced,
                   [&read](const QString& text) { read += text; });
  // The pointer rests on the map on a mark, wet or dry, beside the plot.
  const std::uint32_t under_pointer = GENERATE(1U, 2U);
  CAPTURE(under_pointer);
  rig.hover.point(Hover::By::map, rig.ref(under_pointer));

  SECTION("Enter and Escape have none") {
    CHECK_FALSE(rig.plot.choosePointed());
    CHECK(rig.plot.active());
    CHECK_FALSE(rig.selection.active());
    CHECK_FALSE(rig.plot.stopPointing());
    CHECK(rig.hover.current() == view::Selected{rig.ref(under_pointer)});
  }
  SECTION("a walk begins at its beginning, and leaves the pointer its mark") {
    rig.plot.step(Step::Right);
    CHECK(rig.plot.pointed().name == "Mark 1");
    CHECK(rig.plot.stopPointing());
    CHECK(rig.hover.current() == view::Selected{rig.ref(under_pointer)});
  }
  SECTION("the mark that the keys went to is read out") {
    rig.plot.step(Step::Last);
    rig.hover.point(Hover::By::map, rig.ref(3));
    rig.time.advance(HwmPlotPanel::announce_time);
    REQUIRE(read.size() == 1);
    CHECK(read.front().startsWith(QStringLiteral("Mark 5, ")));
  }
}

TEST_CASE("another layer's plot begins without a mark", "[app][hwm_plot]") {
  Rig rig;
  const view::LayerId other =
      add_marks(rig.projects, QStringLiteral("Other"), spread_marks());
  rig.open();
  rig.plot.step(Step::First);
  REQUIRE(rig.marks.hovered().shown);
  rig.plot.open(other);
  CHECK_FALSE(rig.hover.current());
  CHECK_FALSE(rig.marks.hovered().shown);
  CHECK_FALSE(rig.plot.pointed().shown);
}

TEST_CASE("the keys start from the selected mark", "[app][hwm_plot]") {
  Rig rig;
  rig.selection.select(rig.ref(1));
  rig.plot.openSelected();
  CHECK(rig.plot.active());
  CHECK(rig.plot.chosen().name == "Mark 2");
  rig.plot.step(Step::Right);
  CHECK(rig.plot.pointed().name == "Mark 4");
}

TEST_CASE("choosing a mark selects it and closes the plot", "[app][hwm_plot]") {
  Rig rig;
  rig.plot.open(rig.id);
  CHECK_FALSE(rig.plot.choosePointed());
  CHECK(rig.plot.active());
  int reveals = 0;
  QObject::connect(&rig.selection, &mov::app::Selection::revealRequested,
                   [&reveals] { ++reveals; });
  rig.plot.step(Step::First);
  CHECK(rig.plot.choosePointed());
  CHECK(rig.selection.mark() == rig.ref(0));
  CHECK(reveals == 1);
  CHECK_FALSE(rig.plot.active());
  CHECK_FALSE(rig.hover.current());

  // The selected mark itself: its card comes back.
  rig.plot.openSelected();
  rig.plot.step(Step::First);
  CHECK(rig.plot.choosePointed());
  CHECK_FALSE(rig.plot.active());
  CHECK(rig.selection.mark() == rig.ref(0));
}

TEST_CASE("the plot closes for what is selected already, too",
          "[app][hwm_plot]") {
  Rig rig;
  rig.show();
  SECTION("a mark tapped on the map") {
    rig.selection.select(rig.ref(4));
    rig.plot.openSelected();
    REQUIRE(rig.plot.active());
    rig.pointer.tapAt(PointerRig::pixel_of(spread_marks()[4].location));
    CHECK_FALSE(rig.plot.active());
    CHECK(rig.selection.mark() == rig.ref(4));
  }
  SECTION("the only mark of a class, from the legend") {
    mov::app::HwmWalk walk{rig.projects, rig.selection};
    rig.selection.select(rig.ref(0));
    rig.plot.openSelected();
    walk.showNext(LayerKey{rig.id},
                  mov::app::HwmClass{core::HwmCategory::bin5});
    CHECK_FALSE(rig.plot.active());
    CHECK(rig.selection.mark() == rig.ref(0));
  }
  SECTION("a station tapped on the map") {
    // Dauphin Island's gauge, which has no other beside it.
    const QPointF gauge =
        PointerRig::pixel_of(mov::test::location(30.25, -88.075));
    rig.pointer.tapAt(gauge);
    REQUIRE(rig.selection.station());
    rig.plot.open(rig.id);
    rig.pointer.tapAt(gauge);
    CHECK_FALSE(rig.plot.active());
    CHECK(rig.selection.station());
  }
}

TEST_CASE("the plot closes for a chosen station or mark, and with its layer",
          "[app][hwm_plot]") {
  Rig rig;
  rig.plot.open(rig.id);
  rig.selection.select(rig.ref(3));
  CHECK_FALSE(rig.plot.active());

  // The selection's end leaves it.
  rig.plot.open(rig.id);
  rig.selection.clear();
  CHECK(rig.plot.active());

  rig.projects.remove(0);
  CHECK_FALSE(rig.plot.active());
  CHECK(rig.plot.title().isEmpty());
  rig.plot.open(rig.id);
  CHECK_FALSE(rig.plot.active());
}
