// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QString>
#include <QTimeZone>
#include <catch2/catch_test_macros.hpp>
#include <variant>

#include "catalog_test_support.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using core::ComparisonErrc;
using mov::test::app::pensacola;
using mov::test::app::RunRig;
using mov::test::app::Usgs;
using mov::test::providers::answer;

/// The rig's run at Pensacola's gauge, asked about.
struct Asked {
  RunRig rig;
  view::ProjectStationRef run{.layer = rig.run, .station = 0};
  core::QuantityId level{core::Quantity::water_level};

  [[nodiscard]] app::StationSources stations() const {
    return {.catalogs = rig.layers, .projects = rig.projects};
  }
  [[nodiscard]] QString button(const app::WayOut& way) const {
    return app::button_text(way, stations());
  }
  /// Of the run against `gauge`, which is on MLLW.
  [[nodiscard]] app::Reason of(
      const view::NotCompared& why, const view::StationRef& gauge,
      bool gauge_is_shown = true,
      core::VerticalDatum run_datum = core::VerticalDatum::navd88) const {
    return app::reason_of(why,
                          {.run = run,
                           .gauge = gauge,
                           .against = level,
                           .gauge_is_shown = gauge_is_shown,
                           .within = mov::test::app::five_days()},
                          {.run = QStringLiteral("Fine mesh"),
                           .gauge = QStringLiteral("Pensacola"),
                           .run_datum = run_datum,
                           .gauge_datum = core::VerticalDatum::mllw},
                          rig.pairs.inputs(),
                          {.zone = QTimeZone::utc(), .now = rig.time.now()});
  }
  [[nodiscard]] app::Reason without(const app::GaugeStatus& status) const {
    return app::reason_without_gauge(status, run, level, rig.pairs.inputs(),
                                     stations());
  }
};

}  // namespace

TEST_CASE("the button beside a reason says what it does",
          "[app][comparison_reason]") {
  const Asked asked;
  const view::LayerId run = asked.rig.run;
  CHECK(asked.button({}).isEmpty());
  CHECK(asked.button(app::PairNearest{.station = pensacola()}) ==
        QStringLiteral("Pair with it"));
  CHECK(asked.button(app::StateUnits{.layer = run}) ==
        QStringLiteral("State it…"));
  CHECK(asked.button(app::ShiftRun{.layer = run}) ==
        QStringLiteral("Shift Fine mesh…"));
  CHECK(asked.button(app::ShowOnDatum{.datum = core::coops::Datum::navd88}) ==
        QStringLiteral("Show the gauge on NAVD88"));
  CHECK(asked.button(app::ShowCompared{.what = view::PredictedTide{}}) ==
        QStringLiteral("Show the predicted tide"));
  CHECK(asked.button(app::ShowCompared{
            .what = core::QuantityId{core::Quantity::water_level}}) ==
        QStringLiteral("Show the water level"));
  CHECK(asked.button(app::ShowTime{.time = mov::test::app::five_days()}) ==
        QStringLiteral("Show that time"));
  CHECK(asked.button(app::TryAgain{}) == QStringLiteral("Try again"));
}

TEST_CASE("a gauge that is not on the run's datum says which it lacks",
          "[app][comparison_reason]") {
  const Asked asked;
  const app::Reason reason =
      asked.of(ComparisonErrc::datums_differ, pensacola(), true,
               core::VerticalDatum::odn);
  CHECK(reason.text ==
        QStringLiteral("Pensacola has no Ordnance Datum (Newlyn)."));
  CHECK(std::holds_alternative<app::ShiftRun>(reason.way_out));
}

TEST_CASE("what helps a run without measures", "[app][comparison_reason]") {
  const Asked asked;
  const view::StationRef file =
      view::ProjectStationRef{.layer = asked.rig.run, .station = 0};
  const auto states = [](const app::Reason& reason) {
    return std::holds_alternative<app::StateUnits>(reason.way_out);
  };
  const auto nothing = [](const app::Reason& reason) {
    return not reason.text.isEmpty() and
           std::holds_alternative<std::monostate>(reason.way_out);
  };
  // What a file leaves out can be stated, what a network leaves out cannot.
  for (const ComparisonErrc why : {ComparisonErrc::modeled_unit_unknown,
                                   ComparisonErrc::modeled_datum_unknown}) {
    CHECK(states(asked.of(why, pensacola())));
  }
  for (const ComparisonErrc why : {ComparisonErrc::observed_unit_unknown,
                                   ComparisonErrc::observed_datum_unknown}) {
    CHECK(states(asked.of(why, file)));
    CHECK(nothing(asked.of(why, pensacola())));
  }
  for (const ComparisonErrc why :
       {ComparisonErrc::modeled_station_zero, ComparisonErrc::quantities_differ,
        ComparisonErrc::direction, ComparisonErrc::units_incompatible,
        ComparisonErrc::requested_unit_incompatible}) {
    CHECK(nothing(asked.of(why, pensacola())));
  }
  for (const ComparisonErrc why :
       {ComparisonErrc::datums_differ, ComparisonErrc::observed_station_zero}) {
    CHECK(std::holds_alternative<app::ShowOnDatum>(
        asked.of(why, pensacola()).way_out));
  }
  CHECK(std::holds_alternative<app::ShiftRun>(
      asked.of(ComparisonErrc::datums_differ, file).way_out));

  // The time is another one only where the gauge is shown and can be asked.
  const view::NotCompared late = view::RunAtOtherTime{
      .covers = {.first = mov::test::app::five_days().begin(),
                 .last = mov::test::app::five_days().end()}};
  CHECK(std::holds_alternative<app::ShowTime>(
      asked.of(late, pensacola()).way_out));
  CHECK(nothing(asked.of(late, pensacola(), false)));
  CHECK(nothing(asked.of(late, file)));
  CHECK(nothing(asked.of(core::TooFewTimes{.matched = 1}, pensacola())));
}

TEST_CASE("a layer that is gone cannot be shifted",
          "[app][comparison_reason]") {
  Asked asked;
  asked.rig.projects.remove(0);
  CHECK(asked.button(app::ShiftRun{.layer = asked.run.layer}).isEmpty());
}

TEST_CASE("why a run's station stands without its gauge",
          "[app][comparison_reason]") {
  const Asked asked;
  const auto text = [&asked](const app::GaugeStatus& status) {
    return asked.without(status).text;
  };
  CHECK(text(app::NothingToCompare{}) ==
        QStringLiteral("This station is compared with no gauge."));
  CHECK(text(app::ListsAwaited{}) ==
        QStringLiteral("Waiting for the station lists."));
  CHECK_FALSE(text(app::ChosenGaugeGone{.why = view::WhyGone::layer_removed})
                  .isEmpty());
  CHECK(text(app::GaugeAwaited{.station = pensacola()}) ==
        QStringLiteral("Fetching Pensacola from NOAA CO-OPS."));
  CHECK(text(app::GaugeWithoutData{.station = pensacola()}) ==
        QStringLiteral("Pensacola has no data for the run's time."));
  CHECK(text(app::GaugeOfAnotherTime{.station = pensacola()}) ==
        QStringLiteral("The data of Pensacola are of another time."));
  CHECK(text(app::GaugeNotDrawn{.station = pensacola()})
            .contains(QStringLiteral("Pensacola")));
  CHECK(text(app::GaugeInMemory{.station = pensacola()}).isEmpty());
  CHECK(text(app::GaugeShown{.station = pensacola()}).isEmpty());

  const app::Reason stopped = asked.without(
      app::GaugeUnanswered{.station = pensacola(), .why = app::Cancelled{}});
  CHECK(stopped.text == QStringLiteral("Pensacola: Download stopped."));
  CHECK(std::holds_alternative<app::TryAgain>(stopped.way_out));
}

TEST_CASE("the nearest gauge that has no data of the run's time",
          "[app][comparison_reason]") {
  Asked asked{.rig = RunRig{answer, false}};
  asked.rig.layers.set_unavailable<mov::test::app::Coops>();
  const auto none = [&asked] {
    return asked.without(
        app::NoGaugeNear{.within = asked.rig.pairs.inputs().tolerance});
  };
  CHECK(none().text == QStringLiteral("No gauge within 100 m."));

  asked.rig.layers.install<Usgs>(mov::test::app::layer_of<Usgs>(
      mov::test::app::catalog_of<Usgs>(mov::test::catalog_text("usgs", R"(
{"id": "USGS-02291000", "name": "Old river", "lon": -87.2112, "lat": 30.4144,
 "usgs": {"series": [{"id": "00000000000000000000000000000001",
                      "parameter": "00065", "statistic": "00011",
                      "primary": true, "first": "2001-01-01",
                      "last": "2010-05-04"}]}})"))));
  CHECK(none().text ==
        QStringLiteral("No gauge within 100 m. The nearest, Old river, 1.1 km "
                       "away, has data Jan 1, 2001 to May 4, 2010 only."));
  CHECK(std::holds_alternative<std::monostate>(none().way_out));
}
