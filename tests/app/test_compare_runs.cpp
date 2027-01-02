// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compared stations under a run's measures: the chart's lines and what sits
// out (mov/app/compare_chart_feed.hpp, mov/app/member_runs.hpp), the rows and
// the menu (mov/app/compare_panel.hpp), and what an export takes
// (mov/app/export_source.hpp).

#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "comparison_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

using mov::app::ChartSeries;
using mov::app::ComparePanel;
using mov::app::Drawn;
using mov::app::MemberId;
using mov::app::MenuListModel;
using mov::test::must;
using mov::test::app::add_run;
using mov::test::app::five_days;
using mov::test::app::pensacola;
using mov::test::app::run_of_five_days;
using mov::test::app::station_of_run;
using mov::test::app::storm_level;
using mov::view::LayerId;
using mov::view::Measure;
using mov::view::ModelMeasure;
using mov::view::ModelMinusObserved;
using mov::view::SeriesMeasure;
using mov::view::SeriesRole;
using mov::view::SitsOut;
namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

/// A gauge a long way from the run's stations.
[[nodiscard]] view::StationRef panama_city() {
  return mov::test::app::ref<mov::test::app::Coops>("8729108");
}

/// Compare over five days of a storm at Pensacola, with a run of it, "Fine
/// mesh", two hours late and 0.25 m too high.
struct Rig : mov::test::app::CompareDataRig {
  Rig() : CompareDataRig{mov::test::app::storm_of_five_days} {
    mov::test::app::without_other_networks(layers);
    const core::TimeRange range = five_days();
    REQUIRE(query.setCustomRange(range.begin().time_since_epoch().count(),
                                 range.end().time_since_epoch().count()) ==
            app::Query::RangeOutcome::Accepted);
  }

  [[nodiscard]] bool until(const std::function<bool()>& is) {
    return mov::test::drive_until(
        [this, &is] {
          time.advance(0ms);
          return is();
        },
        30s);
  }
  [[nodiscard]] std::span<const ChartSeries> lines() const {
    return chart->content().series();
  }
  [[nodiscard]] bool draws(SeriesRole role, std::size_t count = 1) {
    return until([this, role, count] {
      return std::ranges::count(lines(), role, [](const ChartSeries& line) {
               return line.series->role();
             }) == static_cast<std::ptrdiff_t>(count);
    });
  }
  /// Takes every thread of `pool`: what is to be made waits for its release().
  [[nodiscard]] bool holds_all_of(mov::test::GlobalPool& pool) {
    const int threads = QThreadPool::globalInstance()->maxThreadCount();
    pool.hold(threads);
    return until([&pool, threads] { return pool.holding() == threads; });
  }
  /// Runs the loop until the pool has nothing to do, and then for the turns in
  /// which its last results are told of.
  [[nodiscard]] bool pool_is_done() {
    int idle = 0;
    return until([&idle] {
      idle += QThreadPool::globalInstance()->activeThreadCount() == 0 ? 1 : 0;
      return idle == 3;
    });
  }
  /// What is chosen of `id`, which is in the set.
  [[nodiscard]] view::MemberChoice choice(MemberId id) const {
    const app::Member* const member = set.find(id);
    REQUIRE(member != nullptr);
    return member->choice;
  }
  /// Whether `id` has a line under the feed's measure.
  [[nodiscard]] bool shows_line(MemberId id) const {
    return std::holds_alternative<Drawn>(must(feed.standing_of(id)));
  }
  /// Why `id` sits out, once it does.
  [[nodiscard]] SitsOut why_out(MemberId id) {
    REQUIRE(until([this, id] {
      return std::holds_alternative<SitsOut>(must(feed.standing_of(id)));
    }));
    return std::get<SitsOut>(must(feed.standing_of(id)));
  }
  [[nodiscard]] std::string text(int row, int role) const {
    return panel.data(panel.index(row), role).toString().toStdString();
  }

  LayerId fine = add_run(projects, run_of_five_days(2.0, 0.25),
                         QStringLiteral("Fine mesh"));
  app::CompareChartFeed feed{{.set = set,
                              .data = *compare,
                              .display = display,
                              .stations = {.catalogs = layers,
                                           .projects = projects,
                                           .answers = &saved},
                              .pairs = pairs},
                             time,
                             time};
  app::Chart* chart = feed.chart();
  app::CompareUndo undo{
      set,
      *compare,
      {.catalogs = layers, .projects = projects, .answers = &saved}};
  ComparePanel panel{{.set = set,
                      .data = *compare,
                      .undo = undo,
                      .feed = feed,
                      .selection = selection,
                      .query = query,
                      .display = display,
                      .stations = {.catalogs = layers,
                                   .projects = projects,
                                   .answers = &saved},
                      .clock = time}};
};

}  // namespace

TEST_CASE("a gauge joins on the datum of the run beside it",
          "[app][compare_runs]") {
  Rig rig;
  const MemberId id = rig.add(pensacola());
  CHECK(view::chosen_datum(view::station_choice(rig.choice(id))) ==
        core::coops::Datum::navd88);
  // As it would be, were it selected.
  rig.select(pensacola());
  CHECK(view::station_choice(rig.choice(id)) == rig.query.request().station);
}

TEST_CASE("a gauge joins on the datum of the run that is compared",
          "[app][compare_runs]") {
  Rig rig;
  const LayerId other = add_run(
      rig.projects,
      mov::test::app::run_of(
          {must(core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                        .unit = core::LengthUnit::meter})
                    .assume_datum(core::VerticalDatum::msl))},
          {}, five_days()),
      QStringLiteral("On MSL"));
  const auto joined_on = [&rig] {
    const MemberId id = rig.add(pensacola());
    return view::chosen_datum(view::station_choice(rig.choice(id)));
  };
  // Hidden on the map, as the others are that are compared from the menu.
  rig.projects.setShown(1, GENERATE(true, false));
  SECTION("without a run it is the first shown one's") {
    CHECK(joined_on() == core::coops::Datum::navd88);
  }
  SECTION("under a run's measure it is that run's") {
    rig.feed.set_measure(ModelMinusObserved{other});
    CHECK(joined_on() == core::coops::Datum::msl);
  }
  SECTION("and so for the station that is selected") {
    rig.select(pensacola());
    rig.feed.set_measure(ModelMinusObserved{other});
    CHECK(joined_on() == core::coops::Datum::msl);
  }
  SECTION("but a datum that the user picked stays") {
    rig.select(pensacola());
    rig.query.show_on(core::coops::Datum::mllw);
    rig.feed.set_measure(ModelMinusObserved{other});
    CHECK(joined_on() == core::coops::Datum::mllw);
  }
  SECTION("and no longer once Observed is shown") {
    rig.feed.set_measure(ModelMinusObserved{other});
    rig.feed.set_measure(SeriesMeasure::observed);
    CHECK(joined_on() == core::coops::Datum::navd88);
  }
}

TEST_CASE("a row's reason is told once", "[app][compare_runs]") {
  Rig rig;
  const MemberId far = rig.landed(panama_city());
  rig.feed.set_measure(ModelMeasure{rig.fine});
  CHECK(rig.why_out(far) == SitsOut{view::NoStationOfRun{}});
  int told = 0;
  QObject::connect(&rig.feed, &app::CompareChartFeed::standingsChanged,
                   &rig.context, [&told] { ++told; });
  // The pairs are looked at again, and nothing here is another.
  add_run(rig.projects, run_of_five_days(), QStringLiteral("Coarse mesh"));
  CHECK(told == 0);
}

TEST_CASE("lines of a shift from before are not drawn", "[app][compare_runs]") {
  Rig rig;
  rig.landed(pensacola());
  // The pool is held when the shift comes: a run's lines can else be there
  // inside set_measure, before there is another shift.
  mov::test::GlobalPool pool{2};
  const bool first_is_there = GENERATE(false, true);
  CAPTURE(first_is_there);
  if (first_is_there) {
    rig.feed.set_measure(ModelMeasure{rig.fine});
    REQUIRE(rig.draws(SeriesRole::model));
  }
  REQUIRE(rig.holds_all_of(pool));
  rig.feed.set_measure(ModelMeasure{rig.fine});

  std::vector<double> firsts;
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context, [&] {
    if (not rig.lines().empty() and
        rig.lines().front().series->role() == SeriesRole::model) {
      firsts.push_back(rig.lines().front().series->plot().values().front());
    }
  });
  mov::test::app::shift(rig.projects, rig.fine, 1.0);
  // Until the new line is there the chart has the one that it had.
  CHECK(rig.lines().size() == 1);
  CHECK(firsts.empty());
  pool.release();
  REQUIRE(rig.until([&] { return not firsts.empty(); }));
  // And what a late one would tell.
  REQUIRE(rig.pool_is_done());
  CHECK(std::ranges::all_of(firsts, [](double level) { return level > 0.9; }));
}

TEST_CASE("another measure of a run is not drawn of a shift from before",
          "[app][compare_runs]") {
  Rig rig;
  rig.landed(pensacola());
  rig.feed.set_measure(ModelMeasure{rig.fine});
  REQUIRE(rig.draws(SeriesRole::model));
  mov::test::GlobalPool pool{2};
  REQUIRE(rig.holds_all_of(pool));
  mov::test::app::shift(rig.projects, rig.fine, 1.0);

  std::vector<double> differences;
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context, [&] {
    if (not rig.lines().empty() and rig.lines().front().series->role() ==
                                        SeriesRole::model_minus_observed) {
      differences.push_back(
          must(rig.lines().front().series->series().samples()[54].value()));
    }
  });
  rig.feed.set_measure(ModelMinusObserved{rig.fine});
  CHECK(differences.empty());
  CHECK(rig.lines().size() == 1);
  CHECK(rig.feed.charted_measure() == Measure{ModelMeasure{rig.fine}});
  pool.release();
  REQUIRE(rig.draws(SeriesRole::model_minus_observed));
  REQUIRE(rig.pool_is_done());
  CHECK(rig.feed.charted_measure() == rig.feed.measure());
  const double shifted = storm_level(52.0, 0.25) + 1.0 - storm_level(54.0);
  CHECK(std::ranges::all_of(differences, [shifted](double difference) {
    return std::abs(difference - shifted) < 1e-9;
  }));
}

TEST_CASE("the measures of a run are there as long as it is one",
          "[app][compare_runs]") {
  Rig rig;
  int told = 0;
  QObject::connect(&rig.feed, &app::CompareChartFeed::measuresChanged,
                   &rig.context, [&told] { ++told; });
  const LayerId coarse =
      add_run(rig.projects, run_of_five_days(), QStringLiteral("Coarse mesh"));
  CHECK(told == 1);
  CHECK(rig.feed.measures() == view::measures(std::vector{rig.fine, coarse}));

  rig.landed(pensacola());
  rig.feed.set_measure(ModelMeasure{coarse});
  REQUIRE(rig.draws(SeriesRole::model));
  SECTION("another one goes") {
    rig.projects.remove(0);
    CHECK(rig.feed.measure() == Measure{ModelMeasure{coarse}});
    CHECK(rig.feed.measures() == view::measures(std::vector{coarse}));
  }
  SECTION("it goes, and Observed is drawn again") {
    rig.projects.remove(1);
    CHECK(rig.feed.measure() == Measure{SeriesMeasure::observed});
    CHECK(told == 2);
    CHECK(rig.draws(SeriesRole::observed));
  }
  SECTION("one that is not there is Observed") {
    rig.feed.set_measure(ModelMeasure{LayerId{99}});
    CHECK(rig.feed.measure() == Measure{SeriesMeasure::observed});
  }
}

TEST_CASE("under Model a gauge's line is that of the run's station at it",
          "[app][compare_runs]") {
  Rig rig;
  const MemberId id = rig.landed(pensacola());
  // The chart always has a line, and says what it is of.
  bool gap = false;
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context,
                   [&] { gap = gap or rig.lines().empty(); });
  const std::size_t sent = rig.sent();
  rig.feed.set_measure(ModelMeasure{rig.fine});
  REQUIRE(rig.draws(SeriesRole::model));
  CHECK_FALSE(gap);
  CHECK(rig.sent() == sent);
  CHECK(rig.feed.charted_measure() == rig.feed.measure());

  const ChartSeries& line = rig.lines().front();
  CHECK(line.owner == station_of_run(rig.fine));
  CHECK(line.label == QStringLiteral("Pensacola"));
  CHECK(line.color.letter() == QStringLiteral("A"));
  CHECK(rig.shows_line(id));

  SECTION("whether the run is shown on the map or hidden") {
    rig.projects.setShown(0, false);
    CHECK(rig.draws(SeriesRole::model));
  }
  SECTION("moved with the run's times and heights") {
    const double before = line.series->plot().values().front();
    mov::test::app::shift(rig.projects, rig.fine, 1.0);
    CHECK(rig.until([&] {
      return not rig.lines().empty() and
             rig.lines().front().series->plot().values().front() > before + 0.9;
    }));
  }
}

TEST_CASE("the difference is the run less what the gauge observed",
          "[app][compare_runs]") {
  Rig rig;
  rig.landed(pensacola());
  rig.feed.set_measure(ModelMinusObserved{rig.fine});
  REQUIRE(rig.draws(SeriesRole::model_minus_observed));
  const ChartSeries& line = rig.lines().front();
  CHECK(line.owner == pensacola());
  const auto samples = line.series->series().samples();
  REQUIRE(samples.size() > 60);
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  CHECK(near(must(samples[54].value()),
             storm_level(52.0, 0.25) - storm_level(54.0)));

  // In feet, all of it at once.
  std::vector<core::Unit> units;
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context, [&] {
    std::ranges::transform(rig.lines(), std::back_inserter(units),
                           [](const ChartSeries& of) {
                             return must(of.series->series().meta().unit());
                           });
  });
  rig.display.chooseUnits(1);
  REQUIRE(rig.until([&] { return not units.empty(); }));
  CHECK(std::ranges::all_of(units, [](const core::Unit& unit) {
    return unit == core::Unit{core::LengthUnit::foot};
  }));
  CHECK(near(must(rig.lines().front().series->series().samples()[54].value()),
             (storm_level(52.0, 0.25) - storm_level(54.0)) / 0.3048));
}

TEST_CASE("who has nothing of the run sits out, with the reason",
          "[app][compare_runs]") {
  Rig rig;
  const MemberId gauge = rig.landed(pensacola());
  const MemberId far = rig.landed(panama_city());
  const MemberId own = rig.landed(station_of_run(rig.fine));

  rig.feed.set_measure(ModelMeasure{rig.fine});
  CHECK(rig.why_out(far) == SitsOut{view::NoStationOfRun{}});
  REQUIRE(rig.draws(SeriesRole::model, 2));  // the run's own station, too
  CHECK(rig.shows_line(own));

  rig.feed.set_measure(ModelMinusObserved{rig.fine});
  CHECK(rig.why_out(own) == SitsOut{view::NoObservations{}});
  CHECK(rig.draws(SeriesRole::model_minus_observed));
  CHECK(rig.shows_line(gauge));

  CHECK(rig.text(1, ComparePanel::StateTextRole) ==
        "Sits out: no station of Fine mesh here");
  CHECK(rig.text(2, ComparePanel::StateTextRole) ==
        "Sits out: no observations");
}

TEST_CASE("a gauge on another datum sits out of the difference alone",
          "[app][compare_runs]") {
  Rig rig;
  rig.query.show_on(core::coops::Datum::mllw);
  const MemberId id = rig.landed(pensacola());
  rig.feed.set_measure(ModelMinusObserved{rig.fine});
  CHECK(rig.why_out(id) ==
        SitsOut{view::NotSubtracted{
            .why = core::ComparisonErrc::datums_differ,
            .against = core::QuantityId{core::Quantity::water_level},
            .gauge_datum = core::VerticalDatum::mllw,
            .run_datum = core::VerticalDatum::navd88}});
  CHECK(rig.text(0, ComparePanel::StateTextRole) ==
        "Sits out: the observations can't be subtracted");
  const std::string note = rig.text(0, ComparePanel::NoteRole);
  CAPTURE(note);
  CHECK(note.contains("NAVD88"));
  CHECK(note.contains("MLLW"));
  rig.feed.set_measure(ModelMeasure{rig.fine});
  CHECK(rig.draws(SeriesRole::model));
}

TEST_CASE("the menu has each run's measures in its group",
          "[app][compare_runs]") {
  Rig rig;
  CHECK(rig.panel.hasRuns());
  const MenuListModel& menu = *rig.panel.measureMenu();
  const auto column = [&menu](int role) {
    return core::to_vector(
        std::views::iota(0, menu.rowCount({})) |
        std::views::transform([&menu, role](int row) {
          return menu.data(menu.index(row), role).toString().toStdString();
        }));
  };
  using Texts = std::vector<std::string>;
  CHECK(column(MenuListModel::LabelRole) == Texts{"Observed", "Predicted",
                                                  "Residual", "Model",
                                                  "Model \u2212 observed"});
  CHECK(column(MenuListModel::GroupRole) ==
        Texts{"Stations", "Stations", "Stations", "Fine mesh", "Fine mesh"});

  rig.landed(pensacola());
  rig.panel.setMeasureIndex(4);
  CHECK(rig.feed.measure() == Measure{ModelMinusObserved{rig.fine}});
  CHECK(rig.panel.measureIndex() == 4);
  CHECK(menu.chosenIndex() == 4);
  CHECK(rig.panel.measureText() ==
        QStringLiteral("Model \u2212 observed · Fine mesh"));
  REQUIRE(rig.draws(SeriesRole::model_minus_observed));
  CHECK(rig.panel.title() == QStringLiteral("Model \u2212 observed"));
  CHECK(rig.panel.chartTitle() == QStringLiteral("Fine mesh minus observed"));
  CHECK(rig.panel.heading() == QStringLiteral("Fine mesh minus observed"));
  CHECK(rig.text(0, ComparePanel::DetailRole)
            .starts_with("Fine mesh \u2212 NOAA CO-OPS"));
  CHECK(rig.text(0, ComparePanel::PeakTimeRole).starts_with("largest"));

  rig.panel.setMeasureIndex(3);
  REQUIRE(rig.draws(SeriesRole::model));
  CHECK(rig.panel.title() == QStringLiteral("Water level"));
  CHECK(rig.panel.chartTitle() == QStringLiteral("Fine mesh"));
  CHECK(rig.text(0, ComparePanel::DetailRole) == "Fine mesh · NAVD88 · 1-h");

  rig.projects.rename(app::LayerKey{rig.fine}, QStringLiteral("Finer mesh"));
  CHECK(column(MenuListModel::GroupRole).back() == "Finer mesh");
  CHECK(rig.panel.measureText() == QStringLiteral("Model · Finer mesh"));

  rig.projects.remove(0);
  CHECK_FALSE(rig.panel.hasRuns());
  CHECK(rig.panel.measureIndex() == 0);
}

TEST_CASE("a row has its peak against the highlighted station's",
          "[app][compare_runs][against]") {
  Rig rig;
  const MemberId gauge = rig.landed(pensacola());
  const MemberId run = rig.landed(station_of_run(rig.fine));
  const auto against = [&rig] {
    return std::vector{rig.text(0, ComparePanel::AgainstRole),
                       rig.text(1, ComparePanel::AgainstRole)};
  };
  using Texts = std::vector<std::string>;
  CHECK(against() == Texts{"", ""});
  rig.set.highlight(gauge);
  CHECK(against() == Texts{"", "0.250 m higher than A, 2 h later"});
  rig.set.highlight(run);
  CHECK(against() == Texts{"0.250 m lower than B, 2 h earlier", ""});
  CHECK(rig.text(0, ComparePanel::SentenceRole)
            .contains("0.250 m lower than B, 2 h earlier"));
}

TEST_CASE("of two air pressures the lowest values are compared",
          "[app][compare_runs][against]") {
  Rig rig;
  const auto landed = [&rig](double later, double deeper, const char* name) {
    return rig.landed(station_of_run(
        add_run(rig.projects, mov::test::app::run_of_pressure(later, deeper),
                QString::fromUtf8(name))));
  };
  const MemberId first = landed(0.0, 0.0, "First");
  landed(2.0, 5.0, "Second");
  rig.set.highlight(first);
  CHECK(rig.text(0, ComparePanel::PeakRole) == "975.0 hPa");
  CHECK(rig.text(0, ComparePanel::PeakTimeRole).starts_with("lowest Sep 16"));
  CHECK(rig.text(0, ComparePanel::SentenceRole)
            .contains("lowest 975.0 hPa at Sep 16"));
  CHECK(rig.text(1, ComparePanel::PeakRole) == "970.0 hPa");
  CHECK(rig.text(1, ComparePanel::AgainstRole) ==
        "5.0 hPa lower than A, 2 h later");
}

TEST_CASE("a station of a run has no peak against itself",
          "[app][compare_runs][against]") {
  Rig rig;
  const LayerId coast = add_run(rig.projects, mov::test::app::run_table(),
                                QStringLiteral("Coast"));
  const MemberId gauge = rig.landed(pensacola());
  const MemberId first = rig.landed(station_of_run(coast));
  const MemberId second =
      rig.landed(view::ProjectStationRef{.layer = coast, .station = 1});
  rig.feed.set_measure(ModelMeasure{coast});
  REQUIRE(rig.draws(SeriesRole::model, 3));
  const auto against = [&rig] {
    return std::vector{rig.text(0, ComparePanel::AgainstRole),
                       rig.text(1, ComparePanel::AgainstRole),
                       rig.text(2, ComparePanel::AgainstRole)};
  };
  using Texts = std::vector<std::string>;
  // The run at the gauge is its first station.
  rig.set.highlight(gauge);
  CHECK(against() == Texts{"", "", "0.9 m lower than A, within 1 h"});
  rig.set.highlight(first);
  CHECK(against() == Texts{"", "", "0.9 m lower than B, within 1 h"});
  rig.set.highlight(second);
  CHECK(against() == Texts{"0.92 m higher than C, within 1 h",
                           "0.92 m higher than C, within 1 h", ""});
}

TEST_CASE("an export takes the run's line with the run's station",
          "[app][compare_runs][export]") {
  Rig rig;
  rig.landed(pensacola());
  rig.landed(panama_city());
  rig.feed.set_measure(ModelMeasure{rig.fine});
  REQUIRE(rig.draws(SeriesRole::model));
  const view::CompareSnapshot taken = app::compare_snapshot(
      {.set = rig.set, .data = *rig.compare, .feed = rig.feed},
      {.catalogs = rig.layers, .projects = rig.projects});
  const auto run_of = [&taken](std::size_t slot) {
    return std::get<view::ReadyMember>(must(taken.members.at(slot)).state)
        .gives;
  };
  const auto given = run_of(0);
  const auto* const there = std::get_if<view::RunOfMember>(&given);
  REQUIRE(there != nullptr);
  CHECK(there->station.ref() == station_of_run(rig.fine));
  CHECK(there->lines.model == rig.lines().front().series);
  const auto given_far = run_of(1);
  const auto* const none = std::get_if<SitsOut>(&given_far);
  REQUIRE(none != nullptr);
  CHECK(*none == SitsOut{view::NoStationOfRun{}});
}
