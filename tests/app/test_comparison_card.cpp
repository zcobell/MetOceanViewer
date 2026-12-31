// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// "Model comparison" in the Details card (mov/app/comparison_card.hpp): the
// table beside a gauge and beside a run, what stands there without one, how
// the pair is changed, and the statistics of the window.

#include <QAbstractItemModel>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "comparison_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/details.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::ComparisonCard;
using mov::app::MeasureRow;
using mov::app::PairPicker;
using mov::app::RunRow;
using mov::test::must;
using mov::test::app::add_level;
using mov::test::app::add_run;
using mov::test::app::CardRig;
using mov::test::app::pensacola;
using mov::test::app::run_of_five_days;
using mov::test::app::sent_with;
using mov::test::app::station_of_run;
using mov::test::providers::answer;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

}  // namespace

TEST_CASE("a gauge has a row for each run beside it", "[app][comparison]") {
  CardRig rig;
  static_cast<void>(add_run(rig.projects, run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));

  const std::vector<RunRow>& rows = rig.rows();
  CHECK(rows[0].name == QStringLiteral("Fine mesh"));
  CHECK(rows[1].name == QStringLiteral("Coarse mesh"));
  CHECK(std::ranges::all_of(rows, [](const RunRow& row) {
    return row.reason.isEmpty() and row.rmse.endsWith(QStringLiteral(" m")) and
           not row.count.isEmpty() and not row.peak.isEmpty();
  }));
  CHECK(rows[0].bias != rows[1].bias);
  // Their chips are the table's: after the gauge's three lines.
  CHECK(rig.card.lines() == QList<int>{3, 4});
  CHECK(rows[0].line_shown);
  CHECK(rig.card.pairText().endsWith(QStringLiteral(" away · on NAVD88")));
  CHECK(rig.card.reason().isEmpty());

  SECTION("a hidden line is told by its chip") {
    rig.details.series()->setVisible(3, false);
    CHECK_FALSE(rig.rows()[0].line_shown);
    CHECK(rig.rows()[1].line_shown);
  }
  SECTION("all measures") {
    CHECK(rig.card.gaugeName() == QStringLiteral("Pensacola"));
    CHECK(rig.card.subtitle().startsWith(
        QStringLiteral("Pensacola 8729840 · m above NAVD88 · Sep 14")));
    CHECK(rig.measure(QStringLiteral("Bias"), 0) == rows[0].bias);
    CHECK(rig.measure(QStringLiteral("R²"), 0).size() == 5);
    CHECK(rows[0].r_squared.size() == 4);
    // Of a level there is no scatter index, and no row for it.
    CHECK_FALSE(std::ranges::contains(rig.card.measures()->rows(),
                                      QStringLiteral("Scatter index"),
                                      &MeasureRow::name));
    CHECK(rig.measure(QStringLiteral("Time compared"), 0) ==
          QStringLiteral("Sep 14"));
  }
  SECTION("a peak that is not told is said the same in both of its rows") {
    REQUIRE_FALSE(rows[0].peak_known);
    const std::vector<MeasureRow>& measures = rig.card.measures()->rows();
    const auto row = [&measures](const char* name) {
      const auto found = std::ranges::find(measures, QString::fromLatin1(name),
                                           &MeasureRow::name);
      REQUIRE(found != measures.end());
      return *found;
    };
    CHECK(row("Peak height").values[0] == rows[0].peak);
    CHECK(row("Peak time").values[0] == rows[0].peak);
    CHECK_FALSE(row("Peak height").known[0]);
    CHECK_FALSE(row("Peak time").known[0]);
    CHECK(row("Bias").known[0]);
  }
  SECTION("a removed run goes") {
    rig.projects.remove(1);
    REQUIRE(rig.has_rows(1));
    CHECK(rig.rows()[0].name == QStringLiteral("Fine mesh"));
  }
  SECTION("the numbers follow the units") {
    rig.settings.update([](view::UserSettings& s) {
      s.preferences.display.units = core::UnitSystem::english;
    });
    REQUIRE(rig.until(
        [&rig] { return rig.rows()[0].rmse.endsWith(QStringLiteral(" ft")); }));
    CHECK(rig.rows().size() == 2);
  }
}

TEST_CASE("a run beside its gauge has the first row, and the others there",
          "[app][comparison]") {
  CardRig rig;
  const view::LayerId second = add_run(rig.projects, run_of_five_days(2.0, 0.2),
                                       QStringLiteral("Coarse mesh"));
  rig.select(station_of_run(second));
  REQUIRE(rig.has_rows(2));
  CHECK(rig.rows()[0].name == QStringLiteral("Coarse mesh"));
  CHECK(rig.rows()[0].line == 0);
  CHECK(rig.rows()[1].name == QStringLiteral("Fine mesh"));
  CHECK(rig.card.gaugeName() == QStringLiteral("Pensacola"));

  SECTION("the same numbers as at the gauge") {
    const RunRow at_run = rig.rows()[0];
    rig.select_gauge();
    REQUIRE(rig.until([&rig] {
      return rig.rows().size() == 2 and rig.rows()[1].line == 4 and
             not rig.rows()[1].waiting;
    }));
    CHECK(rig.rows()[1].bias == at_run.bias);
    CHECK(rig.rows()[1].rmse == at_run.rmse);
    CHECK(rig.rows()[1].count == at_run.count);
  }
}

TEST_CASE("the table keeps its place while the gauge is fetched",
          "[app][comparison]") {
  CardRig rig{[](const HttpRequest& r) {
    auto response = answer(r);
    response.when = mov::test::providers::Hang{};
    return response;
  }};
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.until([&rig] { return rig.card.hasRuns(); }));
  REQUIRE(rig.rows().size() == 1);
  CHECK(rig.rows()[0].waiting);
  CHECK(rig.rows()[0].name == QStringLiteral("Fine mesh"));
  CHECK(rig.card.measures()->rows().empty());
  CHECK(rig.card.note().isEmpty());
}

TEST_CASE("a station with nothing beside it says nothing of runs",
          "[app][comparison]") {
  CardRig rig;
  rig.projects.remove(0);
  rig.select(pensacola());
  REQUIRE(rig.settle());
  CHECK_FALSE(rig.card.shown());
  CHECK_FALSE(rig.card.hasRuns());
  CHECK(rig.choices().isEmpty());
}

TEST_CASE("why there is no table, and what helps", "[app][comparison]") {
  CardRig rig;
  SECTION("no gauge is near: the nearest is offered") {
    // About 1.1 km north of the gauge.
    const view::LayerId far = add_run(
        rig.projects,
        run_of_five_days(0.0, 0.0,
                         {.name = "Bayou", .lat = 30.4144, .lon = -87.2112}),
        QStringLiteral("Far"));
    rig.select(station_of_run(far));
    REQUIRE(rig.until([&rig] { return not rig.card.reason().isEmpty(); }));
    CHECK_FALSE(rig.card.hasRuns());
    CHECK(rig.card.reason().startsWith(
        QStringLiteral("No gauge within 100 m. The nearest is Pensacola, ")));
    CHECK(rig.card.wayOut() == QStringLiteral("Pair with it"));
    CHECK(rig.choices().size() == 2);
    rig.card.takeWayOut(-1);
    // With the run that is beside that gauge.
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[0].name == QStringLiteral("Far"));
    CHECK(rig.card.pairText().contains(QStringLiteral("km away")));
  }
  SECTION("the user wants none, and can have one again") {
    rig.select(station_of_run(rig.run));
    REQUIRE(rig.has_rows(1));
    CHECK(rig.choices() ==
          QStringList{QStringLiteral("Pensacola"), QStringLiteral("None")});
    rig.card.pairs()->choose(1);
    CHECK_FALSE(rig.card.hasRuns());
    CHECK(rig.card.reason() ==
          QStringLiteral("This station is compared with no gauge."));
    // The list's own button is the way to another one.
    CHECK(rig.card.pairText() == QStringLiteral("Choose a gauge"));
    CHECK(rig.card.wayOut().isEmpty());
    CHECK(rig.pairs.choices().manual.size() == 1);
    rig.card.takeWayOut(-1);
    rig.card.takeWayOut(7);
    CHECK_FALSE(rig.card.hasRuns());
    rig.card.pairs()->choose(0);
    REQUIRE(rig.has_rows(1));
    // It follows what is near again, and is no choice of the user's.
    CHECK(rig.pairs.choices().manual.empty());
  }
  SECTION("the request failed: it can be asked again") {
    bool refuse = true;
    CardRig failing{[&refuse](const HttpRequest& r) {
      return refuse ? mov::test::app::refusal() : answer(r);
    }};
    failing.select(station_of_run(failing.run));
    REQUIRE(failing.until([&failing] {
      return failing.card.wayOut() == QStringLiteral("Try again");
    }));
    CHECK(failing.card.reason().startsWith(QStringLiteral("Pensacola: ")));
    refuse = false;
    failing.card.takeWayOut(-1);
    REQUIRE(failing.has_rows(1));
  }
}

TEST_CASE("why a run has no numbers, and what helps", "[app][comparison]") {
  CardRig rig;
  SECTION("its datum is not stated") {
    const view::LayerId run =
        add_level(rig, std::nullopt, QStringLiteral("Unstated"));
    rig.select_gauge();
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[1].reason ==
          QStringLiteral("The datum of Unstated is not stated."));
    CHECK(rig.rows()[1].way_out == QStringLiteral("State it…"));
    CHECK(rig.rows()[1].count.isEmpty());
    // The other run has its numbers.
    CHECK(rig.rows()[0].reason.isEmpty());
    std::vector<std::optional<view::LayerId>> wanted;
    QObject::connect(
        &rig.card, &ComparisonCard::unitsRequested, &rig.card,
        [&wanted](mov::app::LayerKey layer) { wanted.push_back(layer.id()); });
    rig.card.takeWayOut(1);
    CHECK((wanted == std::vector{std::optional{run}}));
  }
  SECTION("the gauge is on another datum that it need not be on") {
    static_cast<void>(
        add_level(rig, core::VerticalDatum::mllw, QStringLiteral("On MLLW")));
    rig.select_gauge();
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[1].reason ==
          QStringLiteral("The gauge is on NAVD88, On MLLW on MLLW."));
    CHECK(rig.rows()[1].way_out == QStringLiteral("Show the gauge on MLLW"));
    rig.card.takeWayOut(1);
    REQUIRE(rig.until([&rig] {
      return rig.rows().size() == 2 and rig.rows()[1].reason.isEmpty() and
             not rig.rows()[1].waiting;
    }));
    CHECK_FALSE(rig.rows()[0].reason.isEmpty());
  }
  SECTION("the same beside a run's station") {
    const view::LayerId on_mllw =
        add_level(rig, core::VerticalDatum::mllw, QStringLiteral("On MLLW"));
    rig.select(station_of_run(on_mllw));
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[0].way_out == QStringLiteral("Show the gauge on MLLW"));
    rig.card.takeWayOut(0);
    REQUIRE(rig.until([&rig] {
      return rig.card.hasRuns() and rig.rows()[0].reason.isEmpty() and
             not rig.rows()[0].waiting;
    }));
    CHECK(sent_with(rig.fake, QStringLiteral("datum=MLLW")) > 0);
  }
  SECTION("the gauge does not have its datum: the run is shifted") {
    const view::LayerId run =
        add_level(rig, core::VerticalDatum::ngvd29, QStringLiteral("Old"));
    rig.select_gauge();
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[1].reason == QStringLiteral("Pensacola has no NGVD29."));
    CHECK(rig.rows()[1].way_out == QStringLiteral("Shift Old…"));
    std::vector<std::optional<view::LayerId>> wanted;
    QObject::connect(
        &rig.card, &ComparisonCard::shiftRequested, &rig.card,
        [&wanted](mov::app::LayerKey layer) { wanted.push_back(layer.id()); });
    rig.card.takeWayOut(1);
    CHECK((wanted == std::vector{std::optional{run}}));
  }
  SECTION("it is of another time") {
    const view::LayerId late =
        add_run(rig.projects, run_of_five_days(), QStringLiteral("Late"));
    mov::test::app::shift(rig.projects, late, 0.0, 24h * 30);
    rig.select_gauge();
    REQUIRE(rig.has_rows(2));
    CHECK(rig.rows()[1].reason ==
          QStringLiteral("Late covers Oct 14 – 19, 2020."));
    CHECK(rig.rows()[1].line == -1);
    CHECK(rig.rows()[1].way_out == QStringLiteral("Show that time"));
    rig.card.takeWayOut(1);
    CHECK(rig.until([&rig] {
      return sent_with(rig.fake, QStringLiteral("begin_date=20201014")) > 0;
    }));
  }
}

TEST_CASE("a gauge opens on what the run beside it has", "[app][comparison]") {
  CardRig rig{mov::test::app::winds_of_five_days};
  rig.layers.install<mov::test::app::Coops>(
      mov::test::app::layer_of<mov::test::app::Coops>(
          mov::test::app::pensacola_with_wind()));
  rig.projects.remove(0);
  const auto component = [](core::Quantity quantity) {
    return core::SeriesMeta::make(
        {.quantity = quantity, .unit = core::SpeedUnit::meter_per_second});
  };
  static_cast<void>(
      add_run(rig.projects,
              mov::test::app::run_of({component(core::Quantity::wind_u),
                                      component(core::Quantity::wind_v)},
                                     {}, mov::test::app::five_days()),
              QStringLiteral("Winds")));
  rig.select_gauge();
  const auto product = [&rig] {
    const auto* const coops =
        std::get_if<view::CoopsChoice>(&rig.query.request().station);
    REQUIRE(coops != nullptr);
    return coops->product().choice;
  };
  CHECK(std::holds_alternative<core::coops::Meteorological>(product()));
  REQUIRE(rig.has_rows(1));
  // A wind is compared by its speed.
  CHECK(rig.rows()[0].bias.endsWith(QStringLiteral("m/s")));
  CHECK(rig.card.pairText().endsWith(QStringLiteral(" away")));

  SECTION("the user goes to the water level, and is led back") {
    rig.query.chooseProduct(0);
    REQUIRE(rig.until([&rig] {
      return rig.card.wayOut() == QStringLiteral("Show the wind speed");
    }));
    CHECK_FALSE(rig.card.hasRuns());
    rig.card.takeWayOut(-1);
    REQUIRE(rig.has_rows(1));
    CHECK(std::holds_alternative<core::coops::Meteorological>(product()));
  }
}

TEST_CASE("runs of different times at the times that all have",
          "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  const view::LayerId late =
      add_run(rig.projects, run_of_five_days(), QStringLiteral("Late"));
  mov::test::app::shift(rig.projects, late, 0.0, 48h);
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  REQUIRE(rig.card.sameTimesText() ==
          QStringLiteral("Same times for both runs"));
  CHECK(rig.card.timeText().isEmpty());
  const QString own = rig.rows()[0].count;
  const QString peak = rig.rows()[0].peak;
  CHECK(own != rig.rows()[1].count);
  rig.card.setSameTimes(true);
  CHECK(rig.rows()[0].count == rig.rows()[1].count);
  CHECK(rig.card.timeText() ==
        QStringLiteral("At the times that both runs have"));
  // A peak needs no common times.
  CHECK(rig.rows()[0].peak == peak);
  rig.card.setSameTimes(false);
  CHECK(rig.rows()[0].count == own);
}

TEST_CASE("the pair is changed in its list", "[app][comparison]") {
  CardRig rig;
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.has_rows(1));
  PairPicker& picker = *rig.card.pairs();
  CHECK(picker.runNames() == QStringList{QStringLiteral("Fine mesh")});
  CHECK(picker.tolerance() == 100);
  CHECK(rig.choices(PairPicker::DetailRole)
            .front()
            .contains(QStringLiteral("NOAA CO-OPS")));
  CHECK(picker.data(picker.index(0), PairPicker::ChosenRole).toBool());

  SECTION("against the predicted tide") {
    REQUIRE(picker.tideOffered());
    picker.setAgainstTide(true);
    REQUIRE(rig.until([&rig] {
      return rig.card.hasRuns() and not rig.rows()[0].waiting and
             not rig.rows()[0].against.isEmpty();
    }));
    CHECK(rig.rows()[0].against ==
          QStringLiteral("against the predicted tide"));
    CHECK(rig.rows()[0].reason.isEmpty());
  }
  SECTION("the tolerance of this session") {
    picker.typeTolerance(QStringLiteral(" 5000 "));
    CHECK(rig.pairs.choices().tolerance == view::PairingTolerance::make(5000));
    for (const char* none : {"", "0", "10001", "1e3", "12.5", "0x10", "far"}) {
      CAPTURE(none);
      picker.typeTolerance(QString::fromLatin1(none));
      CHECK(picker.tolerance() == 5000);
    }
    // The user chose it, so another default changes nothing here.
    rig.pairs.set_default_tolerance(must(view::PairingTolerance::make(300)));
    CHECK(picker.tolerance() == 5000);
  }
  SECTION("until the user says otherwise the default is this session's") {
    rig.pairs.set_default_tolerance(must(view::PairingTolerance::make(300)));
    CHECK(picker.tolerance() == 300);
  }
}

TEST_CASE("the statistics of the window", "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  rig.select_gauge();
  REQUIRE(rig.has_rows(1));
  const QString whole = rig.rows()[0].count;
  const QStringList whole_tiles = rig.tiles();
  CHECK(whole == QStringLiteral("120"));
  mov::app::Chart& chart = *rig.details.chart();

  rig.card.setOfWindow(true);
  // The whole time is shown: the numbers are of that.
  CHECK(rig.card.timeText().isEmpty());
  chart.zoomAt(0.5, 0.25);
  CHECK(rig.rows()[0].count == whole);  // not before the window is still
  rig.time.advance(ComparisonCard::settle_time);
  REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
  // From hour 45 up to hour 75, and the level is 0.1 m an hour.
  CHECK(rig.rows()[0].count == QStringLiteral("30"));
  CHECK(rig.card.timeText() ==
        QStringLiteral(
            "In the window: Sep 15, 2020, 21:00 – Sep 17, 2020, 03:00"));
  CHECK(rig.card.subtitle().endsWith(
      QStringLiteral(" · Sep 15, 2020, 21:00 – Sep 17, 2020, 03:00")));
  CHECK(std::ranges::contains(
      rig.tiles(), QStringLiteral("Peak observed 7.4 m Sep 17, 2020, 02:00")));

  SECTION("and of the whole time again") {
    rig.card.setOfWindow(false);
    REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
    CHECK(rig.rows()[0].count == whole);
    CHECK(rig.card.timeText().isEmpty());
    CHECK(rig.tiles() == whole_tiles);
  }
  SECTION("a station without runs has its tiles of the window") {
    rig.projects.remove(0);
    REQUIRE(rig.until(
        [&rig] { return not rig.card.hasRuns() and rig.card.is_settled(); }));
    CHECK(rig.card.timeText().startsWith(QStringLiteral("In the window: ")));
    CHECK(rig.tiles() != whole_tiles);
  }
}

TEST_CASE("a run that is a constant above its gauge", "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  rig.projects.remove(0);
  static_cast<void>(add_run(rig.projects,
                            mov::test::app::run_of_level([](double hours) {
                              return (0.1 * hours) + 0.5;
                            }),
                            QStringLiteral("Above")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(1));
  const RunRow& row = rig.rows()[0];
  CHECK(row.count == QStringLiteral("120"));
  CHECK(row.bias == QStringLiteral("+0.5 m"));
  CHECK(row.rmse == QStringLiteral("0.5 m"));
  CHECK(row.r_squared == QStringLiteral("1.00"));
  // It rises to the end.
  CHECK(row.peak == QStringLiteral("highest at the end"));
  CHECK_FALSE(row.peak_known);
  const auto said = [&rig](const char* name) {
    return rig.measure(QString::fromUtf8(name), 0);
  };
  CHECK(said("Matched times") == QStringLiteral("120"));
  CHECK(said("Bias") == QStringLiteral("+0.5 m"));
  CHECK(said("RMSE") == QStringLiteral("0.5 m"));
  CHECK(said("R²") == QStringLiteral("1.000"));
  CHECK(said("Nash–Sutcliffe") == QStringLiteral("0.979"));

  SECTION("against the predicted tide, which rises as the gauge does") {
    rig.card.pairs()->setAgainstTide(true);
    REQUIRE(rig.until([&rig] {
      return rig.card.hasRuns() and rig.card.is_settled() and
             not rig.rows()[0].against.isEmpty();
    }));
    CHECK(rig.rows()[0].bias == QStringLiteral("+0.5 m"));
    CHECK(rig.card.details().contains(QStringLiteral("Predicted ")));
  }
}

TEST_CASE("a peak that both have", "[app][comparison]") {
  CardRig rig{mov::test::app::storm_of_five_days};
  rig.projects.remove(0);
  static_cast<void>(add_run(rig.projects, run_of_five_days(2.0, -0.2),
                            QStringLiteral("Late and low")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(1));
  const RunRow& row = rig.rows()[0];
  CHECK(row.peak == QStringLiteral("\u22120.200 m"));
  CHECK(row.peak_timing == QStringLiteral("2 h late"));
  CHECK(row.peak_known);
  CHECK(rig.measure(QStringLiteral("Peak height"), 0) == row.peak);
  CHECK(rig.measure(QStringLiteral("Peak time"), 0) == row.peak_timing);
  CHECK(rig.card.note().isEmpty());
  const mov::app::RunRowListModel& runs = *rig.card.runs();
  const auto text = [&runs](int role) {
    return runs.data(runs.index(0), role).toString();
  };
  CHECK(text(mov::app::RunRowListModel::PeakSummaryRole) ==
        QStringLiteral("Peak \u22120.200 m, 2 h late"));
  CHECK(text(mov::app::RunRowListModel::SummaryRole) ==
        QStringLiteral("Bias %1 · RMSE %2 · R² %3")
            .arg(row.bias, row.rmse, row.r_squared));
  CHECK(text(mov::app::RunRowListModel::SentenceRole)
            .contains(QStringLiteral("2 h late")));
}

TEST_CASE("two runs without common times do not lock the same times in",
          "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  const view::LayerId late =
      add_run(rig.projects, run_of_five_days(), QStringLiteral("Late"));
  mov::test::app::shift(rig.projects, late, 0.0, 24h * 6);
  // The gauge over the times of both.
  rig.select(pensacola());
  const auto range = mov::test::app::five_days();
  REQUIRE(rig.query.setCustomRange(
              range.begin().time_since_epoch().count(),
              (range.end() + 24h * 6).time_since_epoch().count()) ==
          mov::app::Query::RangeOutcome::Accepted);
  rig.time.advance(0ms);
  REQUIRE(rig.has_rows(2));
  REQUIRE(rig.rows()[1].reason.isEmpty());
  REQUIRE_FALSE(rig.card.sameTimesText().isEmpty());
  const QString own = rig.rows()[0].count;

  rig.card.setSameTimes(true);
  CHECK_FALSE(rig.rows()[0].reason.isEmpty());
  CHECK_FALSE(rig.card.sameTimesText().isEmpty());
  rig.card.setSameTimes(false);
  CHECK(rig.rows()[0].count == own);
}

TEST_CASE("the same times are of one comparison", "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  static_cast<void>(add_run(rig.projects, run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  rig.card.setSameTimes(true);
  // The units are others, the comparison is not.
  rig.settings.update([](view::UserSettings& s) {
    s.preferences.display.units = core::UnitSystem::english;
  });
  REQUIRE(rig.has_rows(2));
  CHECK(rig.card.sameTimes());

  const core::StationTable table = *mov::test::app::run_of_five_days(
      0.0, 0.0, {.name = "Bayou", .lat = 30.4144, .lon = -87.2112});
  const auto shared = std::make_shared<const core::StationTable>(table);
  const view::LayerId own = mov::test::app::add_table(
      rig.projects, shared, QStringLiteral("Own gauge"));
  static_cast<void>(add_run(rig.projects, shared, QStringLiteral("Bayou A")));
  static_cast<void>(add_run(rig.projects, shared, QStringLiteral("Bayou B")));
  rig.select(station_of_run(own));
  REQUIRE(rig.has_rows(2));
  CHECK_FALSE(rig.card.sameTimes());
}

TEST_CASE("numbers never stand under another time than theirs",
          "[app][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  mov::app::Chart& chart = *rig.details.chart();
  SECTION("beside runs") {
    rig.select_gauge();
    REQUIRE(rig.has_rows(1));
    const QString whole = rig.rows()[0].count;
    const QStringList tiles = rig.tiles();
    rig.card.setOfWindow(true);
    chart.zoomAt(0.5, 0.25);
    rig.time.advance(ComparisonCard::settle_time);
    // The pool may have answered already, or not.
    CHECK(rig.card.timeText().isEmpty() == (rig.rows()[0].count == whole));
    CHECK(rig.card.timeText().isEmpty() == (rig.tiles() == tiles));
    REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
    CHECK(rig.rows()[0].count != whole);
    CHECK_FALSE(rig.card.timeText().isEmpty());
  }
  SECTION("of a station without runs") {
    rig.projects.remove(0);
    rig.select_gauge();
    REQUIRE(rig.settle());
    const QStringList tiles = rig.tiles();
    rig.card.setOfWindow(true);
    chart.zoomAt(0.5, 0.25);
    rig.time.advance(ComparisonCard::settle_time);
    const auto agree = [&rig, &tiles] {
      return rig.card.timeText().isEmpty() == (rig.tiles() == tiles);
    };
    CHECK(agree());
    REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
    const QString first = rig.card.timeText();
    REQUIRE_FALSE(first.isEmpty());
    CHECK(agree());

    // The whole time, and then another window.
    rig.card.setOfWindow(false);
    CHECK(rig.card.timeText().isEmpty());
    CHECK(agree());
    chart.panBy(0.5);
    rig.card.setOfWindow(true);
    CHECK(rig.card.timeText() != first);
    CHECK(agree());
    REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
    CHECK(rig.card.timeText() != first);
  }
}

TEST_CASE("a reason stays the same while the lines are made anew",
          "[app][comparison]") {
  CardRig rig;
  static_cast<void>(
      add_level(rig, core::VerticalDatum::mllw, QStringLiteral("On MLLW")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  const QString helps = rig.rows()[1].way_out;
  REQUIRE(helps == QStringLiteral("Show the gauge on MLLW"));
  bool same = true;
  QObject::connect(rig.card.runs(), &QAbstractItemModel::dataChanged, &rig.card,
                   [&] { same = same and rig.rows()[1].way_out == helps; });
  rig.settings.update([](view::UserSettings& s) {
    s.preferences.display.units = core::UnitSystem::english;
  });
  REQUIRE(rig.until([&rig] {
    return rig.card.is_settled() and
           rig.rows()[0].rmse.endsWith(QStringLiteral(" ft"));
  }));
  CHECK(same);
}

TEST_CASE("the numbers are not settled while the gauge is awaited",
          "[app][comparison]") {
  CardRig rig{[](const HttpRequest& r) {
    auto response = answer(r);
    response.when = mov::test::providers::Hang{};
    return response;
  }};
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.until([&rig] { return rig.card.hasRuns(); }));
  CHECK_FALSE(rig.card.is_settled());
}

TEST_CASE("the pair's list tells of a change alone", "[app][comparison]") {
  CardRig rig;
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.has_rows(1));
  PairPicker& picker = *rig.card.pairs();
  int told = 0;
  QObject::connect(&picker, &PairPicker::changed, &picker, [&told] { ++told; });
  rig.details.series()->setVisible(0, false);
  rig.details.chart()->zoomAt(0.5, 0.25);
  rig.projects.setLineStyle(0, 1);
  CHECK(told == 0);
  picker.typeTolerance(QStringLiteral("250"));
  CHECK(told == 1);
  rig.projects.rename(mov::app::LayerKey{rig.run}, QStringLiteral("Best"));
  CHECK(told == 2);
  CHECK(picker.runNames() == QStringList{QStringLiteral("Best")});
}
