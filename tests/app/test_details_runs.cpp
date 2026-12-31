// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details chart of a run's station and its gauge, and of a gauge and its
// runs.

#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/details.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::ChartColor;
using mov::app::ChartSeries;
using mov::app::Details;
using mov::app::ModelComparison;
using mov::test::must;
using mov::test::app::add_run;
using mov::test::app::no_data;
using mov::test::app::pensacola;
using mov::test::app::refusal;
using mov::test::app::run_of_five_days;
using mov::test::app::RunRig;
using mov::test::app::sent_with;
using mov::test::app::station_of_run;
using mov::test::providers::answer;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

[[nodiscard]] FakeResponse hung(const HttpRequest& r) {
  FakeResponse response = answer(r);
  response.when = Hang{};
  return response;
}

[[nodiscard]] std::vector<QString> labels(RunRig& rig) {
  const auto series = rig.series();
  std::vector<QString> out;
  std::ranges::transform(series, std::back_inserter(out), &ChartSeries::label);
  return out;
}

/// The unit of each line of the chart.
[[nodiscard]] std::vector<std::optional<core::Unit>> units(RunRig& rig) {
  const auto series = rig.series();
  std::vector<std::optional<core::Unit>> out;
  std::ranges::transform(
      series, std::back_inserter(out),
      [](const ChartSeries& s) { return s.series->series().meta().unit(); });
  return out;
}

/// Shows Pensacola over the runs' five days, and waits for its three lines and
/// `runs` runs'.
void show_gauge(RunRig& rig, std::size_t runs) {
  rig.select(pensacola());
  const auto range = mov::test::app::five_days();
  REQUIRE(rig.query.setCustomRange(range.begin().time_since_epoch().count(),
                                   range.end().time_since_epoch().count()) ==
          mov::app::Query::RangeOutcome::Accepted);
  rig.time.advance(0ms);
  REQUIRE(rig.shows(3 + runs));
}

[[nodiscard]] core::SeriesMeta water_level_above_navd88() {
  return core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                 .unit = core::LengthUnit::meter})
      .assume_datum(core::VerticalDatum::navd88)
      .value();
}

/// Adds the user's own gauge at the runs' station, which measured on the last
/// day alone; its id.
view::LayerId add_file_of_another_time(mov::test::app::DetailsRig& rig) {
  return mov::test::app::add_table(
      rig.projects,
      mov::test::app::run_of(
          {water_level_above_navd88()}, {.name = "Own gauge"},
          mov::test::providers::span(mov::test::app::test_now() - 24h,
                                     mov::test::app::test_now())),
      QStringLiteral("Observed"));
}

/// NDBC's recorded buoy as 42001, which has no wave sensor, and as 42002.
[[nodiscard]] FakeResponse two_buoys(const HttpRequest& r) {
  FakeResponse response = mov::test::providers::any_buoy(r);
  auto* const file =
      std::get_if<mov::test::providers::FakeAnswer>(&response.what);
  if (file == nullptr or file->status != 200 or
      not r.url.toString().contains(QStringLiteral("42001"))) {
    return response;
  }
  // The fourth column after the five of the time.
  static const QRegularExpression waves{
      QStringLiteral("^((?:[^ #\\n]+ +){8})[0-9.]+"),
      QRegularExpression::MultilineOption};
  file->body = QString::fromLatin1(file->body)
                   .replace(waves, QStringLiteral("\\1MM"))
                   .toLatin1();
  return response;
}

}  // namespace

TEST_CASE("a buoy that measured no waves is passed over for the next one",
          "[app][details][runs]") {
  mov::test::app::DetailsRig rig{two_buoys, false};
  rig.layers.set_unavailable<mov::test::app::Coops>();
  rig.layers.set_unavailable<mov::test::app::Usgs>();
  rig.layers.install<mov::test::app::Ndbc>(
      mov::test::app::layer_of<mov::test::app::Ndbc>(
          mov::test::app::catalog_of<mov::test::app::Ndbc>(
              mov::test::catalog_text("ndbc", R"(
{"id":"42001","name":"Near","lon":-90,"lat":26,"ndbc":{"platform_type":"buoy"}},
{"id":"42002","name":"Next","lon":-90,"lat":26.0003,"ndbc":{"platform_type":"buoy"}})"))));
  const view::LayerId waves = add_run(
      rig.projects,
      mov::test::app::run_of(
          {core::SeriesMeta::make({.quantity = core::Quantity::wave_height,
                                   .unit = core::LengthUnit::meter})},
          {.name = "Mooring", .lat = 26.0, .lon = -90.0},
          mov::test::providers::span(mov::test::app::test_now() - 24h,
                                     mov::test::app::test_now())),
      QStringLiteral("Waves"));
  rig.select(station_of_run(waves));
  REQUIRE(mov::test::drive_until(
      [&rig] {
        rig.time.advance(0ms);
        return rig.details.kind() == Details::Kind::Ready and
               not rig.details.refreshing() and
               rig.details.chart()->content().series().size() == 2;
      },
      30s));
  CHECK(rig.details.chart()->content().series()[1].owner ==
        mov::test::app::ref<mov::test::app::Ndbc>("42002"));
  CHECK(rig.details.comparisonNote().isEmpty());
}

TEST_CASE("of a run with many series the compared one stands for it",
          "[app][details][runs]") {
  RunRig rig;
  const auto speed = [](core::Quantity quantity) {
    return core::SeriesMeta::make(
        {.quantity = quantity, .unit = core::SpeedUnit::meter_per_second});
  };
  // The currents' speed, the wind's and its direction, a viscosity, then the
  // water level: more than there are colors, so it has the first one's.
  const view::LayerId run = add_run(
      rig.projects,
      mov::test::app::run_of(
          {speed(core::Quantity::current_u), speed(core::Quantity::current_v),
           speed(core::Quantity::wind_u), speed(core::Quantity::wind_v),
           core::SeriesMeta::make(
               {.quantity = must(core::GenericQuantity::parse(
                    {.token = "eddy_viscosity", .standard_name = {}}))}),
           water_level_above_navd88()},
          {}, mov::test::app::five_days()),
      QStringLiteral("Many series"));
  rig.projects.remove(0);  // the first run, "Fine mesh"
  rig.select(station_of_run(run));
  REQUIRE(mov::test::drive_until(
      [&rig] {
        rig.time.advance(0ms);
        return rig.details.kind() == Details::Kind::Ready and
               not rig.details.refreshing() and
               std::ranges::contains(labels(rig), QStringLiteral("Observed"));
      },
      30s));
  const ChartColor of_layer{stations_of(*rig.projects.find(run))->set().color};
  const auto series = rig.series();
  CHECK(series[4].label == QStringLiteral("Many series"));
  CHECK(series[4].color == of_layer);
  CHECK(series[0].label != QStringLiteral("Many series"));
  CHECK(series[0].color != of_layer);
  // The tiles are the first series'.
  const mov::app::StatListModel& tiles = *rig.details.stats();
  REQUIRE(tiles.rowCount({}) > 0);
  CHECK(tiles.data(tiles.index(0), mov::app::StatListModel::ColorRole)
            .value<ChartColor>() == series[0].color);
}

TEST_CASE("a run of wind or current beside a gauge leads with its speed",
          "[app][details][runs]") {
  struct Vector {
    core::Quantity u;
    core::Quantity v;
    std::string_view speed;
  };
  const Vector of = GENERATE(Vector{.u = core::Quantity::wind_u,
                                    .v = core::Quantity::wind_v,
                                    .speed = "wind_speed"},
                             Vector{.u = core::Quantity::current_u,
                                    .v = core::Quantity::current_v,
                                    .speed = "current_speed"});
  CAPTURE(of.speed);
  mov::test::app::DetailsRig rig{answer};
  const auto table = [&of] {
    const auto component = [](core::Quantity quantity) {
      return core::SeriesMeta::make(
          {.quantity = quantity, .unit = core::SpeedUnit::meter_per_second});
    };
    return mov::test::app::run_of({component(of.u), component(of.v)}, {},
                                  mov::test::app::five_days());
  };
  const view::LayerId own = mov::test::app::add_table(
      rig.projects, table(), QStringLiteral("Own gauge"));
  const view::LayerId run =
      add_run(rig.projects, table(), QStringLiteral("Fine mesh"));
  rig.select(station_of_run(run));
  const auto lines = [&rig] { return rig.details.chart()->content().series(); };
  // Of the gauge its speed.
  const auto is_gauge = [own](const ChartSeries& s) {
    return s.owner == station_of_run(own);
  };
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        return rig.details.kind() == Details::Kind::Ready and
               not rig.details.refreshing() and
               std::ranges::any_of(lines(), is_gauge);
      },
      30s));
  const auto token_of = [](const ChartSeries& s) {
    return core::token(s.series->series().meta().quantity());
  };
  const ChartSeries& first = lines().front();
  CHECK(token_of(first) == of.speed);
  CHECK(first.owner == station_of_run(run));
  CHECK(first.label == QStringLiteral("Fine mesh"));
  CHECK(first.color ==
        ChartColor{stations_of(*rig.projects.find(run))->set().color});
  CHECK(first.starts_visible);
  CHECK(rig.details.seriesTitle().endsWith(QStringLiteral("speed"),
                                           Qt::CaseInsensitive));
  // The gauge's speed, too, and no component of either until it is asked for.
  REQUIRE(std::ranges::count_if(lines(), is_gauge) == 1);
  const ChartSeries& gauge = *std::ranges::find_if(lines(), is_gauge);
  CHECK(token_of(gauge) == of.speed);
  CHECK(gauge.starts_visible);
  CHECK(std::ranges::none_of(lines(), [&](const ChartSeries& s) {
    return s.starts_visible and (token_of(s) == core::token(of.u) or
                                 token_of(s) == core::token(of.v));
  }));
  // The tiles are the speed's, in the run's color.
  const mov::app::StatListModel& tiles = *rig.details.stats();
  REQUIRE(tiles.rowCount({}) > 0);
  CHECK(tiles.data(tiles.index(0), mov::app::StatListModel::ColorRole)
            .value<ChartColor>() == first.color);
  CHECK(rig.sent() == 0);
}

TEST_CASE("a run's station is shown beside its gauge", "[app][details][runs]") {
  RunRig rig;
  rig.select_run();
  const auto series = rig.series();
  // The run in its layer's color and under its name, then the gauge.
  CHECK(labels(rig) ==
        std::vector{QStringLiteral("Fine mesh"), QStringLiteral("Observed"),
                    QStringLiteral("Predicted"), QStringLiteral("Residual")});
  CHECK(series[0].owner == station_of_run(rig.run));
  CHECK(series[1].owner == pensacola());
  const auto& layer = *stations_of(*rig.projects.find(rig.run));
  CHECK(series[0].color == ChartColor{layer.set().color});
  CHECK(std::holds_alternative<view::SeriesColor>(series[1].color.kind()));
  CHECK_FALSE(series[3].starts_visible);

  // The gauge on the run's datum, over its time.
  CHECK(sent_with(rig.fake, QStringLiteral("datum=NAVD")) > 0);
  CHECK(sent_with(rig.fake, QStringLiteral("begin_date=20200914")) > 0);

  // Each has a chip; the title and the footer are the run's.
  CHECK(rig.details.stationName() == QStringLiteral("Pensacola"));
  CHECK(rig.details.sourceName() == QStringLiteral("Fine mesh"));
  CHECK(rig.details.series()->rowCount({}) == 4);
  CHECK(rig.details.comparisonNote().isEmpty());
  CHECK(rig.details.fetchAge() ==
        QStringLiteral(
            "From Fine mesh · Pensacola (NOAA CO-OPS) updated just now"));
  rig.time.advance(3min);
  CHECK(rig.details.fetchAge() ==
        QStringLiteral(
            "From Fine mesh · Pensacola (NOAA CO-OPS) updated 3 min ago"));

  // Its tiles have its color, too.
  const mov::app::StatListModel& tiles = *rig.details.stats();
  REQUIRE(tiles.rowCount({}) > 0);
  CHECK(tiles.data(tiles.index(0), mov::app::StatListModel::ColorRole)
            .value<ChartColor>() == ChartColor{layer.set().color});
}

TEST_CASE("a layer of observations is shown alone", "[app][details][runs]") {
  RunRig rig;
  rig.projects.setModel(0, false);
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(1));
  CHECK(rig.details.comparisonNote().isEmpty());
  CHECK(rig.sent() == 0);
  CHECK(rig.details.fetchAge() == QStringLiteral("From Fine mesh"));
  CHECK_FALSE(rig.details.refreshNote().isEmpty());
}

TEST_CASE("the run is there before its gauge", "[app][details][runs]") {
  RunRig rig{hung};
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.notes(QStringLiteral("Fetching Pensacola from NOAA CO-OPS.")));
  CHECK(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.details.refreshing());
  CHECK(rig.details.refreshingText().startsWith(QStringLiteral("Fetching · ")));
  CHECK_FALSE(rig.details.refreshNote().isEmpty());
  CHECK(rig.series().size() == 1);
  const mov::app::Debut own = must(rig.series().front().debut);

  // The user hides the run and looks closer meanwhile.
  mov::app::Chart& chart = *rig.details.chart();
  chart.zoomAt(0.5, 0.25);
  chart.setVisible(0, false);
  const core::TimeRange window = must(chart.viewport()).window();

  SECTION("which comes into the window as it is") {
    REQUIRE(mov::test::drive_until(
        [&rig] {
          static_cast<void>(rig.fake.transport->complete_all(answer));
          return rig.series().size() == 4;
        },
        30s));
    CHECK((must(chart.viewport()).window() == window));
    CHECK_FALSE(chart.visibility()[0]);
    CHECK(chart.visibility()[1]);
    CHECK_FALSE(chart.visibility()[3]);  // the residual starts hidden
    // Only the new lines are drawn in.
    CHECK(rig.series()[0].debut == own);
    CHECK(rig.series()[1].debut != own);
    CHECK(rig.series()[1].debut == rig.series()[2].debut);
  }
  SECTION("until it is cancelled") {
    rig.details.cancel();
    CHECK_FALSE(rig.details.refreshing());
    CHECK(rig.series().size() == 1);
    CHECK(
        rig.details.comparisonNote().startsWith(QStringLiteral("Pensacola: ")));
    CHECK(rig.details.refreshNote().isEmpty());
  }
  SECTION("and never comes to another station") {
    const view::LayerId other =
        add_run(rig.projects, mov::test::app::prediction_table(),
                QStringLiteral("Tide"));
    rig.select(station_of_run(other));
    static_cast<void>(rig.fake.transport->complete_all(answer));
    REQUIRE(mov::test::drive_until(
        [&rig] {
          return mov::providers::Network::live_jobs() == 0 and
                 rig.details.kind() == Details::Kind::Ready;
        },
        30s));
    CHECK(rig.series().size() == 1);
    CHECK(rig.series().front().owner == station_of_run(other));
  }
}

TEST_CASE("an own file without the run's time leaves the pair to the gauge",
          "[app][details][runs]") {
  RunRig rig;
  const view::LayerId own = add_file_of_another_time(rig);
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(4));
  CHECK(rig.series()[1].owner == pensacola());
  CHECK(rig.details.comparisonNote().isEmpty());

  // Moved to the run's time it is the partner again.
  mov::test::app::shift(
      rig.projects, own, 0.0,
      mov::test::app::five_days().begin() - (mov::test::app::test_now() - 24h));
  REQUIRE(rig.shows(2));
  CHECK(rig.series()[1].owner == station_of_run(own));
}

TEST_CASE("why no gauge is beside a run", "[app][details][runs]") {
  SECTION("a catalog that is still to come may have it") {
    mov::test::app::DetailsRig rig{answer, false};
    const view::LayerId run =
        add_run(rig.projects, run_of_five_days(), QStringLiteral("Run"));
    rig.select(station_of_run(run));
    REQUIRE(rig.settle());
    CHECK(rig.details.comparisonNote() ==
          QStringLiteral("Waiting for the station lists."));
    CHECK(rig.sent() == 0);
    CHECK(rig.details.refreshNote() ==
          QStringLiteral("The data come from a file"));
    // It comes, but another one may be nearer.
    rig.layers.install<mov::test::app::Coops>(
        mov::test::app::layer_of<mov::test::app::Coops>(
            mov::test::app::coops_stations()));
    CHECK(rig.sent() == 0);
    mov::test::app::without_other_networks(rig.layers);
    CHECK(rig.details.comparisonNote() ==
          QStringLiteral("Fetching Pensacola from NOAA CO-OPS."));
  }
  SECTION("none is near") {
    RunRig rig;
    const view::LayerId run = add_run(rig.projects, mov::test::app::run_table(),
                                      QStringLiteral("Coarse"));
    rig.select(view::ProjectStationRef{.layer = run, .station = 1});
    REQUIRE(rig.settle());
    CHECK(rig.details.comparisonNote() ==
          QStringLiteral("No gauge within 100 m to compare with."));
    CHECK(rig.sent() == 0);
  }
  SECTION("it has no data: none is left, until a refresh asks again") {
    bool none = true;
    RunRig rig{
        [&none](const HttpRequest& r) { return none ? no_data() : answer(r); }};
    rig.select(station_of_run(rig.run));
    REQUIRE(
        rig.notes(QStringLiteral("Pensacola has no data for the run's time.")));
    CHECK(rig.details.refreshNote().isEmpty());
    none = false;
    rig.details.refresh();
    REQUIRE(rig.shows(4));
    CHECK(rig.details.comparisonNote().isEmpty());
  }
  SECTION("it only predicts then: a refresh asks it again") {
    RunRig rig{[](const HttpRequest& r) {
      return mov::test::app::asks_for(r, "predictions") ? answer(r) : no_data();
    }};
    rig.select(station_of_run(rig.run));
    const QString none =
        QStringLiteral("Pensacola has no data for the run's time.");
    REQUIRE(rig.notes(none));
    const std::size_t sent = rig.sent();
    CHECK(rig.details.refreshNote().isEmpty());
    rig.details.refresh();
    CHECK(rig.details.refreshing());
    REQUIRE(rig.settle());
    REQUIRE(rig.notes(none));
    CHECK(rig.sent() >= sent + 2);  // the six-minute values, then the hourly
  }
  SECTION("it had no data, and another session is opened") {
    bool none = true;
    RunRig rig{
        [&none](const HttpRequest& r) { return none ? no_data() : answer(r); }};
    rig.select(station_of_run(rig.run));
    REQUIRE(
        rig.notes(QStringLiteral("Pensacola has no data for the run's time.")));
    none = false;
    rig.saved.replace({});
    REQUIRE(rig.shows(4));
  }
  SECTION("the station that the user chose has data of another time") {
    RunRig rig;
    const view::LayerId own = add_file_of_another_time(rig);
    rig.pairs.replace_choices(
        {.manual = {{{.layer = rig.run, .station = 0}, station_of_run(own)}}});
    rig.select(station_of_run(rig.run));
    REQUIRE(rig.notes(
        QStringLiteral("The data of Own gauge are of another time.")));
    CHECK(rig.series().size() == 1);
    CHECK(rig.sent() == 0);
  }
  SECTION("the user's own file has data of another time, and nobody is left") {
    mov::test::app::DetailsRig rig{answer, false};
    rig.layers.set_unavailable<mov::test::app::Coops>();
    mov::test::app::without_other_networks(rig.layers);
    const view::LayerId run =
        add_run(rig.projects, run_of_five_days(), QStringLiteral("Run"));
    static_cast<void>(add_file_of_another_time(rig));
    rig.select(station_of_run(run));
    REQUIRE(rig.settle());
    CHECK(rig.details.comparisonNote() ==
          QStringLiteral("The data of Own gauge are of another time."));
    CHECK(rig.sent() == 0);
  }
  SECTION("its request failed, until a refresh") {
    bool refuse = true;
    RunRig rig{[&refuse](const HttpRequest& r) {
      return refuse ? refusal() : answer(r);
    }};
    rig.select(station_of_run(rig.run));
    REQUIRE(mov::test::drive_until(
        [&rig] {
          rig.time.advance(0ms);
          return rig.details.comparisonNote().startsWith(
              QStringLiteral("Pensacola: "));
        },
        30s));
    CHECK(rig.details.kind() == Details::Kind::Ready);
    CHECK_FALSE(rig.details.refreshing());
    CHECK(rig.details.fetchAge() == QStringLiteral("From Fine mesh"));
    CHECK(rig.details.refreshNote().isEmpty());
    refuse = false;
    rig.details.refresh();
    REQUIRE(rig.shows(4));
  }
}

TEST_CASE("a refresh of a run's station fetches its gauge again",
          "[app][details][runs]") {
  bool refuse = false;
  RunRig rig{[&refuse](const HttpRequest& r) {
    return refuse ? refusal() : answer(r);
  }};
  rig.select_run();
  rig.time.advance(5min);
  const std::size_t sent = rig.sent();
  CHECK(rig.details.refreshNote().isEmpty());

  SECTION("and says that it is new") {
    rig.details.refresh();
    CHECK(rig.details.refreshing());
    CHECK(rig.details.refreshingText().startsWith(
        QStringLiteral("Refreshing · ")));
    CHECK(rig.series().size() == 4);
    REQUIRE(rig.settle());
    CHECK(rig.sent() > sent);
    CHECK(rig.details.fetchAge() ==
          QStringLiteral(
              "From Fine mesh · Pensacola (NOAA CO-OPS) updated just now"));
    CHECK(rig.details.notRefreshed().isEmpty());
  }
  SECTION("and says why it is not") {
    refuse = true;
    rig.details.refresh();
    REQUIRE(rig.settle());
    CHECK_FALSE(rig.details.notRefreshed().isEmpty());
    CHECK(rig.details.fetchAge() ==
          QStringLiteral(
              "From Fine mesh · Pensacola (NOAA CO-OPS) updated 5 min ago"));
    CHECK(rig.series().size() == 4);
  }
}

TEST_CASE("a gauge is shown beside its runs", "[app][details][runs]") {
  RunRig rig;
  const view::LayerId second = add_run(rig.projects, run_of_five_days(2.0, 0.2),
                                       QStringLiteral("Coarse mesh"));
  show_gauge(rig, 2);
  CHECK(labels(rig) ==
        std::vector{QStringLiteral("Observed"), QStringLiteral("Predicted"),
                    QStringLiteral("Residual"), QStringLiteral("Fine mesh"),
                    QStringLiteral("Coarse mesh")});
  CHECK(rig.series()[4].owner == station_of_run(second));
  CHECK(rig.series()[3].color != rig.series()[4].color);
  // On the runs' datum, which nobody picked.
  const auto* const asked =
      std::get_if<view::CoopsChoice>(&rig.query.request().station);
  REQUIRE(asked != nullptr);
  CHECK(asked->datum_by() == view::DatumBy::follows_run);
  CHECK(sent_with(rig.fake, QStringLiteral("datum=NAVD")) > 0);
  CHECK(rig.details.series()->rowCount({}) == 5);
  CHECK(rig.details.comparisonNote().isEmpty());

  SECTION("a name, a color and a line are drawn again, not fetched") {
    const std::size_t sent = rig.sent();
    const auto shared = rig.series()[3].series;
    rig.projects.rename(mov::app::LayerKey{rig.run}, QStringLiteral("Best"));
    CHECK(rig.series()[3].label == QStringLiteral("Best"));
    rig.projects.setPaletteSlot(0, 5);
    CHECK(rig.series()[3].color ==
          ChartColor{stations_of(*rig.projects.find(rig.run))->set().color});
    rig.projects.setLineStyle(0, 1);
    CHECK(rig.series()[3].line ==
          stations_of(*rig.projects.find(rig.run))->set().line);
    CHECK(rig.series()[3].series == shared);
    CHECK(rig.sent() == sent);
  }
  SECTION("a removed run goes, and the rest stays") {
    rig.projects.remove(1);
    CHECK(rig.series().size() == 4);
    CHECK(rig.details.kind() == Details::Kind::Ready);
  }
  SECTION("a run of another time has no line") {
    mov::test::app::shift(rig.projects, second, 0.0, 24h * 30);
    REQUIRE(rig.shows(4));
    CHECK(labels(rig).back() == QStringLiteral("Fine mesh"));
  }
}

TEST_CASE("a chart has the runs of six layers at most",
          "[app][details][runs]") {
  RunRig rig;
  for (int i = 0; i < 7; ++i) {
    static_cast<void>(add_run(rig.projects, run_of_five_days(i),
                              QStringLiteral("Run %1").arg(i)));
  }
  SECTION("of a gauge") {
    show_gauge(rig, ModelComparison::max_runs);
    CHECK(rig.series().size() == 3 + ModelComparison::max_runs);
  }
  SECTION("of a run, itself among them") {
    rig.select(station_of_run(rig.run));
    REQUIRE(rig.shows(3 + ModelComparison::max_runs));
    CHECK(labels(rig).front() == QStringLiteral("Fine mesh"));
    // A table of them has room for all: the gauge, then the seven others.
    const std::vector<mov::app::Beside>& beside = rig.comparison.beside();
    REQUIRE(beside.size() == 8);
    CHECK(std::holds_alternative<mov::app::NetworkGauge>(beside.front().who));
    const auto* const last = std::get_if<mov::app::RunLine>(&beside.back().who);
    REQUIRE(last != nullptr);
    CHECK(last->against ==
          view::ComparedWith{core::QuantityId{core::Quantity::water_level}});
    CHECK(last->distance < core::Length::in(1.0, core::LengthUnit::meter));
    CHECK(mov::test::drive_until(
        [&beside] {
          return std::ranges::all_of(beside, &mov::app::Beside::landed);
        },
        30s));
  }
}

TEST_CASE("new units come to every line in one turn", "[app][details][runs]") {
  RunRig rig;
  static_cast<void>(add_run(rig.projects, run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(5));
  std::vector<bool> mixed;
  QObject::connect(
      rig.details.chart(), &mov::app::Chart::contentChanged,
      rig.details.chart(), [&] {
        const auto now = units(rig);
        mixed.push_back(std::ranges::adjacent_find(
                            now, std::ranges::not_equal_to{}) != now.end());
      });
  const std::size_t sent = rig.sent();
  rig.settings.update([](view::UserSettings& s) {
    s.preferences.display.units = core::UnitSystem::english;
  });
  REQUIRE(mov::test::drive_until(
      [&rig] {
        return units(rig).front() == core::Unit{core::LengthUnit::foot};
      },
      30s));
  REQUIRE(rig.shows(5));
  CHECK_FALSE(mixed.empty());
  CHECK(std::ranges::none_of(mixed, std::identity{}));
  CHECK(rig.sent() == sent);

  SECTION("also when they are changed back at once") {
    const auto set = [&rig](core::UnitSystem system) {
      rig.settings.update([system](view::UserSettings& s) {
        s.preferences.display.units = system;
      });
    };
    set(core::UnitSystem::metric);
    set(core::UnitSystem::english);
    set(core::UnitSystem::metric);
    REQUIRE(mov::test::drive_until(
        [&rig] {
          return units(rig).front() == core::Unit{core::LengthUnit::meter};
        },
        30s));
    REQUIRE(rig.shows(5));
    CHECK(std::ranges::none_of(mixed, std::identity{}));
  }
}

TEST_CASE("whatever is made first, a chart has one unit",
          "[app][details][runs]") {
  mov::test::GlobalPool pool{1};
  RunRig rig;
  const view::LayerId coarse = add_run(rig.projects, run_of_five_days(2.0, 0.2),
                                       QStringLiteral("Coarse mesh"));
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(5));
  // From here on the pool makes one thing after the other, once it is let go.
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 30s));
  int contents = 0;
  int mixed = 0;
  QObject::connect(rig.details.chart(), &mov::app::Chart::contentChanged,
                   rig.details.chart(), [&] {
                     const auto now = units(rig);
                     ++contents;
                     mixed += std::ranges::adjacent_find(
                                  now, std::ranges::not_equal_to{}) != now.end()
                                  ? 1
                                  : 0;
                   });
  const auto set = [&rig](core::UnitSystem system) {
    rig.settings.update([system](view::UserSettings& s) {
      s.preferences.display.units = system;
    });
  };
  const auto shown_in = [&rig](core::LengthUnit unit) {
    return mov::test::drive_until(
        [&rig, unit] { return units(rig).front() == core::Unit{unit}; }, 30s);
  };

  SECTION("the lines beside it") {
    set(core::UnitSystem::english);
    pool.release();
    REQUIRE(shown_in(core::LengthUnit::foot));
    CHECK(contents == 1);
  }
  SECTION("the station's own, which waits for the lines") {
    set(core::UnitSystem::english);
    // Another line's series now come after them.
    mov::test::app::shift(rig.projects, coarse, 0.1);
    pool.release();
    REQUIRE(shown_in(core::LengthUnit::foot));
    CHECK(contents == 1);
  }
  SECTION("series of units that nobody wants any more") {
    set(core::UnitSystem::english);
    set(core::UnitSystem::metric);
    set(core::UnitSystem::english);
    pool.release();
    REQUIRE(shown_in(core::LengthUnit::foot));
  }
  REQUIRE(rig.shows(5));
  CHECK(mixed == 0);
}

TEST_CASE("a line that is made after another station was selected is dropped",
          "[app][details][runs]") {
  mov::test::GlobalPool pool{1};
  RunRig rig;
  static_cast<void>(add_run(rig.projects, run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  const view::LayerId other = add_run(
      rig.projects, mov::test::app::prediction_table(), QStringLiteral("Tide"));
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(5));
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 30s));
  rig.settings.update([](view::UserSettings& s) {
    s.preferences.display.units = core::UnitSystem::english;
  });
  rig.select(station_of_run(other));
  pool.release();
  REQUIRE(rig.shows(1));
  // Nor does one come later.
  CHECK_FALSE(mov::test::drive_until(
      [&rig] { return rig.series().size() != 1; }, 200ms));
  CHECK(rig.series().front().owner == station_of_run(other));
}

TEST_CASE(
    "the gauge of two runs is on the first one's datum, whichever is selected",
    "[app][details][runs]") {
  RunRig rig;
  const view::LayerId on_mllw = add_run(
      rig.projects,
      mov::test::app::run_of(
          {core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                   .unit = core::LengthUnit::meter})
               .assume_datum(core::VerticalDatum::mllw)
               .value()},
          {}, mov::test::app::five_days()),
      QStringLiteral("On MLLW"));
  const auto datum_of = [&rig](std::size_t line) {
    return rig.series()[line].series->series().meta().datum();
  };
  rig.select(station_of_run(on_mllw));
  REQUIRE(rig.shows(5));
  CHECK(labels(rig).back() == QStringLiteral("Fine mesh"));
  CHECK(sent_with(rig.fake, QStringLiteral("datum=NAVD")) > 0);
  CHECK(sent_with(rig.fake, QStringLiteral("datum=MLLW")) == 0);
  // Nothing is moved from one datum to another in silence.
  CHECK(datum_of(0) == core::VerticalDatum::mllw);
  CHECK(datum_of(1) == core::VerticalDatum::navd88);
  CHECK(datum_of(4) == core::VerticalDatum::navd88);

  SECTION("the other run asks for nothing more") {
    const auto sent = rig.sent();
    rig.select(station_of_run(rig.run));
    REQUIRE(rig.shows(5));
    CHECK(labels(rig).back() == QStringLiteral("On MLLW"));
    CHECK(datum_of(1) == core::VerticalDatum::navd88);
    CHECK(rig.sent() == sent);
  }
  SECTION("without the first it is on the second's") {
    rig.projects.remove(0);
    REQUIRE(rig.shows(4));
    CHECK(sent_with(rig.fake, QStringLiteral("datum=MLLW")) > 0);
    CHECK(datum_of(1) == core::VerticalDatum::mllw);
  }
}

TEST_CASE("a run is compared with the predicted tide alone",
          "[app][details][runs]") {
  RunRig rig;
  rig.pairs.compare_with(rig.run, mov::app::Against::predicted_tide);
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.shows(2));
  CHECK(labels(rig) ==
        std::vector{QStringLiteral("Fine mesh"), QStringLiteral("Predicted")});
  CHECK(sent_with(rig.fake, QStringLiteral("product=predictions")) > 0);
  CHECK(sent_with(rig.fake, QStringLiteral("product=water_level")) == 0);
  CHECK(rig.details.comparisonNote().isEmpty());

  SECTION("until it is not") {
    rig.pairs.compare_with(rig.run, mov::app::Against::measured);
    REQUIRE(rig.shows(4));
  }
}

TEST_CASE("a run that the user moves takes its gauge along",
          "[app][details][runs]") {
  RunRig rig;
  rig.select_run();
  mov::test::app::shift(rig.projects, rig.run, 0.5, 24h * 7);
  REQUIRE(mov::test::drive_until(
      [&rig] {
        rig.time.advance(0ms);
        return sent_with(rig.fake, QStringLiteral("begin_date=20200921")) > 0;
      },
      30s));
  REQUIRE(rig.shows(4));
  CHECK(rig.details.kind() == Details::Kind::Ready);
}

TEST_CASE("a run and its gauge are exported each under its own station",
          "[app][details][runs][export]") {
  RunRig rig;
  rig.select_run();
  const auto snapshot = mov::app::station_snapshot(
      *rig.details.chart(), {.catalogs = rig.layers, .projects = rig.projects});
  REQUIRE(snapshot.has_value());
  REQUIRE(snapshot->series.size() == 4);
  const std::vector<view::ExportStation> stations =
      view::stations_of(*snapshot);
  REQUIRE(stations.size() == 2);
  // The run's file has one text for its station's id and name.
  CHECK(stations[0].named().id.view() == "Pensacola");
  CHECK(stations[0].named().name.view() == "Fine mesh");
  CHECK(stations[1].named().name.view() == "Pensacola");
  CHECK(stations[1].named().id.view() == "8729840");
}
