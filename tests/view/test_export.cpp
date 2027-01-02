// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// From what a chart shows to the tables an export writes
// (mov/view/export.hpp; docs/chart-design.md section 6.4): which series go
// into which table, why a format cannot hold them and in which order the
// reasons are reported, that a plan always gives its tables, what the files
// say read back, and the names proposed for them.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/export.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/station_ref.hpp"

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using namespace std::chrono_literals;
using namespace mov::test::exports;
using core::LengthUnit;
using core::Quantity;
using core::VerticalDatum;
using view::DataFormat;
using view::ImageFormat;
using view::RangeChoice;
using view::SeriesChoice;

namespace {

view::DataExport shown_as(DataFormat format) {
  return {.format = format,
          .series = SeriesChoice::shown,
          .range = RangeChoice::whole};
}

view::DataExport asking(DataFormat format, SeriesChoice series,
                        RangeChoice range) {
  return {.format = format, .series = series, .range = range};
}

using Planned = std::expected<view::ExportPlan, view::ExportProblem>;

const view::DataPlan& data_of(const Planned& planned) {
  REQUIRE(planned.has_value());
  const auto* data = std::get_if<view::DataPlan>(&planned->task());
  REQUIRE(data != nullptr);
  return *data;
}

/// The problem, as the type expected of it.
template <class Problem>
Problem problem_of(const Planned& planned) {
  REQUIRE_FALSE(planned.has_value());
  CAPTURE(planned.error().index());
  const auto* problem = std::get_if<Problem>(&planned.error());
  REQUIRE(problem != nullptr);
  return *problem;
}

/// The plan's tables, whichever its format.
std::vector<view::PlannedTable> planned_tables(const Planned& planned) {
  return std::visit(
      core::Overloaded{[](const view::CsvPlan& csv) { return csv.tables; },
                       [](const auto& one) {
                         return std::vector<view::PlannedTable>{one.table};
                       }},
      data_of(planned).tables());
}

/// The tables it prepares, whichever its format.
std::vector<core::StationTable> tables_of(const view::DataPlan& plan) {
  auto prepared = view::prepare_export(plan);
  return std::visit(
      core::Overloaded{
          [](view::CsvTables& csv) { return std::move(csv.tables); },
          [](auto& one) {
            return std::vector<core::StationTable>{std::move(one.table)};
          }},
      prepared);
}

view::CompareSlot slot(std::size_t i) {
  return mov::test::must(view::CompareSlot::make(i));
}

/// A gauge's water level and tide on MLLW, over three hours.
std::vector<core::TimeSeries> tide_gauge() {
  return {hourly(observed_at(VerticalDatum::mllw), {1.0, 2.0, 3.0}),
          hourly(predicted_at(VerticalDatum::mllw), {0.5, 1.5, 2.5})};
}

std::vector<core::TimeSeries> level_on(VerticalDatum datum) {
  return {hourly(observed_at(datum), {1.0, 2.0, 3.0})};
}

}  // namespace

// ---- Which series, in which table ----

TEST_CASE("a station's shown series make one table", "[view][export]") {
  const auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::station_netcdf}) {
    const auto planned = view::plan_export(shown_as(format), chart);
    const auto tables = tables_of(data_of(planned));
    REQUIRE(tables.size() == 1);
    REQUIRE(tables.front().schema().size() == 2);  // no hidden residual
    CHECK(tables.front().schema()[0].quantity() ==
          core::QuantityId{Quantity::water_level});
    CHECK(tables.front().schema()[1].quantity() ==
          core::QuantityId{Quantity::water_level_prediction});
    CHECK(tables.front().station(core::StationIndex{0}).name.view() ==
          "Grand Isle");
    CHECK(tables.front().times(core::StationIndex{0}).size() == 3);
    CHECK(planned->notes().skipped.empty());
  }
}

namespace {

/// A gauge between two runs, whose stations have the names of the gauge or
/// none, as `runs` have them.
view::DetailsSnapshot beside_runs(
    const std::vector<view::ExportStation>& runs) {
  const auto level = [](double value) {
    return display_of({hourly(
        {.quantity = Quantity::water_level, .datum = VerticalDatum::navd88},
        {value, value})});
  };
  auto chart = station_chart(gauge("8761305", "Shell Beach"), level(1.0));
  std::ranges::for_each(runs, [&](const view::ExportStation& run) {
    std::ranges::copy(charted(run, level(2.0)),
                      std::back_inserter(chart.series));
  });
  return chart;
}

using IdAndName = std::pair<std::string, std::string>;
std::vector<IdAndName> named_in(const view::DetailsSnapshot& chart) {
  return core::to_vector(
      view::stations_of(chart) |
      std::views::transform([](const view::ExportStation& s) {
        return IdAndName{s.named().id.view(), s.named().name.view()};
      }));
}

}  // namespace

TEST_CASE("the stations of a chart are told apart", "[view][export]") {
  const auto fine = run_station(1, "Fine mesh", "8761305", "Shell Beach");
  const IdAndName shell_beach{"8761305", "Shell Beach"};
  CHECK(named_in(beside_runs({})) == std::vector{shell_beach});
  // Alone it is as its file has it.
  CHECK(named_in(station_chart(fine, display_of(tide_gauge()))) ==
        std::vector{shell_beach});
  CHECK(named_in(beside_runs(
            {fine, run_station(2, "Coarse mesh", "13", "13"),
             // Again, and a layer of the same name.
             fine, run_station(3, "Fine mesh", "8761305", ""),
             run_station(4, "Fine mesh", "8761305", "Shell Beach")})) ==
        std::vector<IdAndName>{
            shell_beach,
            {"8761305_Fine mesh", "Shell Beach (Fine mesh)"},
            {"13", "Coarse mesh"},
            {"8761305_Fine mesh_2", "Fine mesh"},
            {"8761305_Fine mesh_3", "Shell Beach (Fine mesh)"}});
}

TEST_CASE("each series of a chart goes under its own station",
          "[view][export]") {
  const auto chart =
      beside_runs({run_station(1, "Fine mesh", "8761305", "Shell Beach"),
                   run_station(2, "Coarse mesh", "8761305", "Shell Beach")});
  const std::vector<std::string> ids{"8761305", "8761305_Fine mesh",
                                     "8761305_Coarse mesh"};
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::station_netcdf}) {
    CAPTURE(format);
    const auto planned = view::plan_export(shown_as(format), chart);
    std::vector<std::string> written;
    for (const core::StationTable& table : tables_of(data_of(planned))) {
      std::ranges::transform(table.stations(), std::back_inserter(written),
                             [&table](core::StationIndex i) {
                               return std::string{table.station(i).id.view()};
                             });
    }
    CHECK(written == ids);
    CHECK(planned->file_name().starts_with("noaa_coops-8761305-"));
  }
  // The gauge hidden: the file is named after the first run's.
  auto of_runs = chart;
  of_runs.series.front().shown = false;
  const auto planned = view::plan_export(shown_as(DataFormat::csv), of_runs);
  CHECK_FALSE(planned->file_name().contains("noaa_coops"));
  CHECK(planned->file_name().contains("8761305"));
  CHECK(planned_tables(planned).front().size() == 2);
}

TEST_CASE("a computed speed brings its own station's components alone",
          "[view][export]") {
  // Both files have their components in the same columns.
  const auto wind = [] {
    const auto of = [](Quantity q, double value, view::SeriesOrigin origin) {
      return view::SeriesInput{
          .series =
              hourly({.quantity = q, .unit = core::SpeedUnit::meter_per_second},
                     {value}),
          .role = view::InputRole::other,
          .surface = std::nullopt,
          .origin = origin};
    };
    constexpr core::ColumnIndex u{0};
    constexpr core::ColumnIndex v{1};
    return std::make_shared<const view::DisplayedSeries>(view::display_series(
        {of(Quantity::wind_u, 3.0, view::FromColumn{u}),
         of(Quantity::wind_v, 4.0, view::FromColumn{v}),
         of(Quantity::wind_speed, 5.0, view::FromComponents{{u, v}})},
        core::UnitSystem::metric));
  };
  auto chart = station_chart(run_station(1, "Fine mesh", "1", "A"), wind());
  const std::size_t of_first = chart.series.size();
  std::ranges::copy(charted(run_station(2, "Own file", "2", "B"), wind()),
                    std::back_inserter(chart.series));
  const auto written = [&chart] {
    std::vector<std::string> out;
    for (const core::StationTable& table : tables_of(
             data_of(view::plan_export(shown_as(DataFormat::csv), chart)))) {
      const std::string id{table.station(core::StationIndex{0}).id.view()};
      std::ranges::transform(table.schema(), std::back_inserter(out),
                             [&id](const core::SeriesMeta& meta) {
                               return id + " " +
                                      std::string{core::token(meta.quantity())};
                             });
    }
    return out;
  };
  const auto all = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(all.has_value());
  CHECK(all->notes().computed == std::vector<std::string>{"Wind speed"});
  // The second station's speed is hidden: nothing brings its components.
  chart.series[of_first].shown = false;
  CHECK(written() == std::vector<std::string>{"1 wind_u", "1 wind_v"});
  CHECK(planned_tables(view::plan_export(shown_as(DataFormat::csv), chart))
            .front()
            .size() == 1);
  // The other way round.
  chart.series[of_first].shown = true;
  chart.series[0].shown = false;
  CHECK(written() == std::vector<std::string>{"2 wind_u", "2 wind_v"});
}

TEST_CASE("an IMEDS file of a chart has a line of every station",
          "[view][export]") {
  const auto chart =
      beside_runs({run_station(1, "Fine mesh", "8761305", "Shell Beach")});
  const auto planned = view::plan_export(shown_as(DataFormat::imeds), chart);
  const auto tables = tables_of(data_of(planned));
  REQUIRE(tables.size() == 1);
  CHECK(tables.front().stations().size() == 2);
}

TEST_CASE("all of a station's series include the hidden ones",
          "[view][export]") {
  const auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  const auto planned =
      view::plan_export(view::DataExport{.format = DataFormat::csv,
                                         .series = SeriesChoice::all,
                                         .range = RangeChoice::whole},
                        chart);
  const auto tables = tables_of(data_of(planned));
  REQUIRE(tables.size() == 1);
  CHECK(tables.front().schema().size() == 3);
}

TEST_CASE("a station netCDF file has a comment on what the user changed",
          "[view][export]") {
  const auto comment_with = [](view::SeriesNote note, std::string name) {
    auto inputs = std::vector<view::SeriesInput>{
        {.series = level_on(VerticalDatum::mllw).front(),
         .role = view::InputRole::observed,
         .surface = std::nullopt,
         .note = std::move(note)}};
    const auto chart = station_chart(
        gauge("8761724", std::move(name)),
        std::make_shared<const view::DisplayedSeries>(
            view::display_series(std::move(inputs), core::UnitSystem::metric)));
    const auto planned =
        view::plan_export(shown_as(DataFormat::station_netcdf), chart);
    CHECK(planned->notes().altered.size() ==
          std::get<view::StationNetcdfPlan>(data_of(planned).tables())
              .comment.transform([](const std::string&) { return 1U; })
              .value_or(0U));
    return std::get<view::StationNetcdfTable>(
               view::prepare_export(data_of(planned)))
        .comment;
  };
  CHECK_FALSE(comment_with({}, "Grand Isle").has_value());
  CHECK(comment_with({.moved = "raised 0.12 m"}, "Grand Isle") ==
        "8761724 (Grand Isle), Water level: raised 0.12 m");
  CHECK(comment_with({.moved = "1 h later", .stated = "unit m stated"}, "") ==
        "8761724, Water level: 1 h later; unit m stated");
  // The writer refuses a longer text, and the data matter more.
  const std::string all = mov::test::must(comment_with(
      {.moved = std::string(io::StationNcWriteOptions::max_option_bytes, 'x')},
      "Grand Isle"));
  CHECK(all == "1 series changed by the user");
}

TEST_CASE("a data file holds no series that is computed from others",
          "[view][export]") {
  const auto speed = [](Quantity q, double value) {
    return hourly({.quantity = q, .unit = core::SpeedUnit::meter_per_second},
                  {value});
  };
  const auto display =
      std::make_shared<const view::DisplayedSeries>(view::display_series(
          {{.series = speed(Quantity::wind_u, 3.0),
            .role = view::InputRole::other,
            .surface = std::nullopt,
            .origin = view::FromColumn{core::ColumnIndex{0}}},
           {.series = speed(Quantity::wind_v, 4.0),
            .role = view::InputRole::other,
            .surface = std::nullopt,
            .origin = view::FromColumn{core::ColumnIndex{1}}},
           {.series = speed(Quantity::wind_gust, 6.0),
            .role = view::InputRole::other,
            .surface = std::nullopt,
            .origin = view::FromColumn{core::ColumnIndex{2}}},
           {.series = speed(Quantity::wind_speed, 5.0),
            .role = view::InputRole::other,
            .surface = std::nullopt,
            .origin = view::FromComponents{{core::ColumnIndex{0},
                                            core::ColumnIndex{1}}}}},
          core::UnitSystem::metric));
  const auto place_of = [&display](Quantity q) {
    return static_cast<std::size_t>(std::ranges::distance(
        display->series.begin(),
        std::ranges::find(display->series, core::QuantityId{q},
                          [](const view::ShownSeries& s) {
                            return s.series().meta().quantity();
                          })));
  };
  auto chart = station_chart(gauge("8761724", "Grand Isle"), display);
  const auto tokens_in = [](const Planned& planned) {
    std::vector<std::string> tokens;
    for (const view::PlannedTable& table : planned_tables(planned)) {
      for (const auto& series : table.front().series) {
        tokens.emplace_back(core::token(series->series().meta().quantity()));
      }
    }
    return tokens;
  };
  // The components are hidden at first, and shown last: the file has them all
  // the same, in the file's order.
  CHECK(place_of(Quantity::wind_speed) == 0);
  CHECK_FALSE(chart.series[place_of(Quantity::wind_u)].shown);
  const std::vector<std::string> own{"wind_u", "wind_v", "wind_gust"};
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::station_netcdf}) {
    CAPTURE(format);
    for (const SeriesChoice series : {SeriesChoice::shown, SeriesChoice::all}) {
      CHECK(tokens_in(view::plan_export(
                asking(format, series, RangeChoice::whole), chart)) == own);
    }
  }
  CHECK(tokens_in(view::plan_export(
            asking(DataFormat::csv, SeriesChoice::all, RangeChoice::whole),
            compare_chart({view::CompareMember{
                .state = view::ReadyMember{.station = gauge("8761724", "GI"),
                                           .display = display},
                .shown = true}}))) == own);

  // It is told, by its name; an image has it.
  const auto told = [](const view::ExportRequest& request,
                       const view::ExportSnapshot& of) {
    const auto planned = view::plan_export(request, of);
    REQUIRE(planned.has_value());
    return planned->notes().computed;
  };
  const std::vector<std::string> speed_name{"Wind speed"};
  CHECK(told(shown_as(DataFormat::csv), chart) == speed_name);
  CHECK(told(view::ImageExport{ImageFormat::png}, chart).empty());
  // Once for all the members that have it.
  const auto twin = [&display](const char* id) {
    return view::CompareMember{
        .state =
            view::ReadyMember{.station = gauge(id, id), .display = display},
        .shown = true};
  };
  CHECK(told(asking(DataFormat::csv, SeriesChoice::all, RangeChoice::whole),
             compare_chart({twin("8761724"), twin("8729840")})) == speed_name);

  // The speed alone is shown: a file has its components, but for an IMEDS
  // file, which holds one series of a station.
  bool& speed_shown = chart.series[place_of(Quantity::wind_speed)].shown;
  bool& u_shown = chart.series[place_of(Quantity::wind_u)].shown;
  chart.series[place_of(Quantity::wind_gust)].shown = false;
  CHECK(tokens_in(view::plan_export(shown_as(DataFormat::csv), chart)) ==
        std::vector<std::string>{"wind_u", "wind_v"});
  CHECK(problem_of<view::NothingToExport>(
            view::plan_export(shown_as(DataFormat::imeds), chart))
            .why == view::NothingReason::only_computed);
  CHECK(view::plan_export(view::ImageExport{ImageFormat::png}, chart)
            .has_value());
  // Hidden, it is not told of, and brings nothing.
  speed_shown = false;
  u_shown = true;
  CHECK(told(shown_as(DataFormat::csv), chart).empty());
  CHECK(tokens_in(view::plan_export(shown_as(DataFormat::csv), chart)) ==
        std::vector<std::string>{"wind_u"});
  u_shown = false;
  CHECK(problem_of<view::NothingToExport>(
            view::plan_export(shown_as(DataFormat::csv), chart))
            .why == view::NothingReason::all_hidden);
}

TEST_CASE("a compared station's computed speed gives its components to a file",
          "[view][export][compare]") {
  const core::QuantityId current_speed =
      mov::test::must(core::GenericQuantity::parse(
          {.token = "current_speed", .standard_name = "sea_water_speed"}));
  const auto speed = [](const core::QuantityId& q, double value,
                        view::SeriesOrigin origin) {
    return view::SeriesInput{
        .series = hourly({.quantity = q,
                          .unit = core::SpeedUnit::meter_per_second,
                          .label = std::string{core::token(q)}},
                         {value}),
        .role = view::InputRole::other,
        .surface = std::nullopt,
        .origin = origin};
  };
  constexpr core::ColumnIndex u{0};
  constexpr core::ColumnIndex v{1};
  const auto display =
      std::make_shared<const view::DisplayedSeries>(view::display_series(
          {speed(Quantity::current_u, 3.0, view::FromColumn{u}),
           speed(Quantity::current_v, 4.0, view::FromColumn{v}),
           speed(current_speed, 5.0, view::FromComponents{{u, v}})},
          core::UnitSystem::metric));
  const view::CompareMember run{
      .state = view::ReadyMember{.station = gauge("8761724", "GI"),
                                 .display = display},
      .shown = true};
  auto chart = compare_chart({run, member(gauge("8729840", "Pensacola"),
                                          level_on(VerticalDatum::mllw))});

  const auto csv = view::plan_export(shown_as(DataFormat::csv), chart);
  const auto tables = planned_tables(csv);
  CHECK(std::ranges::count_if(tables, [](const view::PlannedTable& table) {
          return table.front().station.id.view() == "8761724";
        }) == 2);
  CHECK(csv->notes().computed == std::vector<std::string>{"current_speed"});

  // An IMEDS file goes without the station, and says why.
  const view::SkippedMember left_out{.slot = slot(0),
                                     .station = named("8761724", "GI"),
                                     .why = view::OnlyComputed{}};
  const auto imeds = view::plan_export(shown_as(DataFormat::imeds), chart);
  REQUIRE(imeds.has_value());
  CHECK(imeds->notes().skipped == std::vector{left_out});
  chart.members.at(1) = std::nullopt;
  CHECK(problem_of<view::NothingToExport>(
            view::plan_export(shown_as(DataFormat::imeds), chart)) ==
        view::NothingToExport{.why = view::NothingReason::only_computed,
                              .skipped = {left_out}});
}

TEST_CASE("the window keeps the samples in it", "[view][export]") {
  auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  const view::DataExport in_window{.format = DataFormat::csv,
                                   .series = SeriesChoice::shown,
                                   .range = RangeChoice::window};
  chart.window = core::TimeRange::make(t0 + 1h, t0 + 2h).value();
  const auto planned = view::plan_export(in_window, chart);
  const auto tables = tables_of(data_of(planned));
  const auto times = tables.front().times(core::StationIndex{0});
  REQUIRE(times.size() == 1);
  CHECK(times.front() == t0 + 1h);

  chart.window = core::TimeRange::make(t0 + 3h, t0 + 4h).value();
  problem_of<view::NothingToExport>(view::plan_export(in_window, chart));
  chart.window = std::nullopt;
  problem_of<view::NothingToExport>(view::plan_export(in_window, chart));
  CHECK(view::plan_export(shown_as(DataFormat::csv), chart).has_value());
}

TEST_CASE("a compare CSV has a table per quantity, unit and datum",
          "[view][export]") {
  const auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), level_on(VerticalDatum::mllw)),
       member(project_station("wave", "Buoy"),
              {hourly(wave_height, {1.0, std::nullopt})}),
       member(project_station("usgs", "River"),
              level_on(VerticalDatum::navd88)),
       member(project_station("other", "Bay"), level_on(VerticalDatum::mllw)),
       member(project_station("s1", "One"), level_on(VerticalDatum::stnd)),
       member(project_station("s2", "Two"), level_on(VerticalDatum::stnd))});
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  std::vector<std::vector<std::string>> stations;
  for (const view::PlannedTable& table : planned_tables(planned)) {
    auto& names = stations.emplace_back();
    for (const view::PlannedStation& s : table) {
      names.emplace_back(s.station.id.view());
      CHECK(s.series.size() == 1);
    }
  }
  // The order in which the keys are met; a station datum is a token, so two
  // stations share its table.
  CHECK(stations ==
        std::vector<std::vector<std::string>>{
            {"8761724", "other"}, {"wave"}, {"usgs"}, {"s1", "s2"}});
}

TEST_CASE("the measure decides what a compare export holds", "[view][export]") {
  auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), tide_gauge()),
       member(project_station("wave", "Buoy"), {hourly(wave_height, {1.0})}),
       member(gauge("8729840", "Pensacola"), tide_gauge(), false)},
      view::SeriesMeasure::residual);
  const auto shown = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(planned_tables(shown).size() == 1);
  const auto only = planned_tables(shown).front().front();
  CHECK(only.series.front()->role() == view::SeriesRole::residual);
  // The buoy sits out; the hidden gauge was the user's choice.
  REQUIRE(shown->notes().skipped.size() == 1);
  CHECK(shown->notes().skipped.front() ==
        view::SkippedMember{.slot = slot(1),
                            .station = named("wave", "Buoy"),
                            .why = view::SitsOut{view::NoPredictions{}}});

  const auto all =
      view::plan_export(view::DataExport{.format = DataFormat::csv,
                                         .series = SeriesChoice::all,
                                         .range = RangeChoice::whole},
                        chart);
  CHECK(planned_tables(all).size() == 4);  // two gauges' three, and waves
  CHECK(all->notes().skipped.empty());
}

// ---- Predictions in place of observations ----

namespace {

/// A gauge whose observed half did not come, or that never had one.
std::vector<core::TimeSeries> tide_only() {
  return {hourly(predicted_at(VerticalDatum::mllw), {0.5, 1.5, 2.5})};
}

view::NamedMember member_in(std::size_t i, const char* id, const char* name) {
  return {.slot = slot(i), .station = named(id, name)};
}

}  // namespace

TEST_CASE("a run's lines are exported under who made them",
          "[view][export][runs]") {
  const auto kind = [](VerticalDatum datum) {
    mov::test::exports::Kind level = observed_at(datum);
    level.label = "Water level of the run";
    return level;
  };
  const auto beside = [&](view::CompareMember of, VerticalDatum datum,
                          const view::ExportStation& at) {
    auto& ready = std::get<view::ReadyMember>(of.state);
    const view::RunAnswer lines = view::run_lines(
        ready.display,
        display_of(
            {hourly(kind(datum), {2.0, 3.0}), hourly(wave_height, {1.0, 1.0})},
            view::InputRole::model),
        core::QuantityId{core::Quantity::water_level},
        core::QuantityId{core::Quantity::water_level});
    REQUIRE(lines.has_value());
    ready.gives = view::RunOfMember{.station = at, .lines = *lines};
    return of;
  };
  const auto node7 = run_station(4, "Storm", "node7", "Node 7");
  const auto node8 = run_station(4, "Storm", "node8", "Node 8", 1);
  const auto without = [](view::CompareMember of) {
    std::get<view::ReadyMember>(of.state).gives =
        view::SitsOut{view::NoStationOfRun{}};
    return of;
  };
  const std::vector<view::CompareMember> members{
      beside(member(gauge("8761724", "Grand Isle"),
                    {hourly(observed_at(VerticalDatum::mllw), {1.5, 2.0})}),
             VerticalDatum::mllw, node7),
      beside(member(gauge("8729840", "Pensacola"),
                    {hourly(observed_at(VerticalDatum::mllw), {1.0, 1.0})}),
             VerticalDatum::msl, node8),
      without(member(gauge("8729108", "Panama City"),
                     {hourly(observed_at(VerticalDatum::mllw), {1.0, 1.0})}))};
  const view::LayerId storm{4};
  const auto ids = [](const auto& plan) {
    std::vector<std::string> all;
    for (const auto& table : planned_tables(plan)) {
      for (const auto& of : table) {
        all.emplace_back(of.station.id.view());
      }
    }
    return all;
  };
  using Ids = std::vector<std::string>;

  SECTION("the model's under the run's station") {
    const auto chart = compare_chart(members, view::ModelMeasure{storm});
    const auto plan = view::plan_export(shown_as(DataFormat::csv), chart);
    REQUIRE(plan.has_value());
    CHECK(ids(plan) == Ids{"node7", "node8"});
    REQUIRE(plan->notes().skipped.size() == 1);
    CHECK(plan->notes().skipped.front() ==
          view::SkippedMember{.slot = slot(2),
                              .station = named("8729108", "Panama City"),
                              .why = view::SitsOut{view::NoStationOfRun{}}});
    // All that the run has there: its waves, too.
    const auto all = view::plan_export(
        asking(DataFormat::csv, SeriesChoice::all, RangeChoice::whole), chart);
    REQUIRE(all.has_value());
    CHECK(ids(all) == Ids{"node7", "node7", "node8", "node8"});
  }
  SECTION("the model's once, where two gauges have one station of it") {
    const auto chart = compare_chart(
        {beside(member(gauge("8761724", "Grand Isle"),
                       {hourly(observed_at(VerticalDatum::mllw), {1.5, 2.0})}),
                VerticalDatum::mllw, node7),
         beside(member(gauge("8761725", "Grand Isle, too"),
                       {hourly(observed_at(VerticalDatum::mllw), {1.4, 2.1})}),
                VerticalDatum::mllw, node7)},
        view::ModelMeasure{storm});
    for (const DataFormat format :
         {DataFormat::csv, DataFormat::station_netcdf, DataFormat::imeds}) {
      CAPTURE(format);
      const auto plan = view::plan_export(shown_as(format), chart);
      REQUIRE(plan.has_value());
      CHECK(ids(plan) == Ids{"node7"});
      CHECK(plan->notes().skipped.empty());
    }
  }
  SECTION("the difference under the gauge's") {
    const auto chart = compare_chart(members, view::ModelMinusObserved{storm});
    const auto plan = view::plan_export(shown_as(DataFormat::csv), chart);
    REQUIRE(plan.has_value());
    CHECK(ids(plan) == Ids{"8761724"});
    CHECK(planned_tables(plan).front().front().series.front()->role() ==
          view::SeriesRole::model_minus_observed);
    CHECK(plan->file_name().contains("-model-minus-observed"));
    REQUIRE(plan->notes().skipped.size() == 2);
    CHECK(plan->notes().skipped.front().why ==
          view::SkipReason{view::SitsOut{view::NotSubtracted{
              .why = core::ComparisonErrc::datums_differ,
              .against = core::QuantityId{core::Quantity::water_level},
              .gauge_datum = VerticalDatum::mllw,
              .run_datum = VerticalDatum::msl}}});
  }
}

TEST_CASE("a plan names the members with predictions for observations",
          "[view][export][compare]") {
  auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), tide_gauge()),
       member(gauge("8729840", "Pensacola"), tide_only()),
       member(gauge("8735180", "Dauphin Island"), tide_only(), false)});
  const std::vector stand_ins{member_in(1, "8729840", "Pensacola")};
  for (const view::ExportRequest& request :
       {view::ExportRequest{shown_as(DataFormat::csv)},
        view::ExportRequest{shown_as(DataFormat::station_netcdf)},
        view::ExportRequest{view::ImageExport{ImageFormat::png}},
        view::ExportRequest{view::ImageExport{ImageFormat::pdf}}}) {
    CAPTURE(request.index());
    const auto planned = view::plan_export(request, chart);
    REQUIRE(planned.has_value());
    CHECK(planned->notes().stand_ins == stand_ins);
    CHECK(planned->notes().skipped.empty());
  }
  // Everything, the hidden one's too; the gauge's own prediction is none.
  const auto all = view::plan_export(
      asking(DataFormat::csv, SeriesChoice::all, RangeChoice::whole), chart);
  REQUIRE(all.has_value());
  CHECK(all->notes().stand_ins ==
        std::vector{member_in(1, "8729840", "Pensacola"),
                    member_in(2, "8735180", "Dauphin Island")});
  // Asked for themselves they stand in for nothing.
  chart.measure = view::SeriesMeasure::predicted;
  const auto predicted = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(predicted.has_value());
  CHECK(predicted->notes().empty());
}

TEST_CASE("an IMEDS file takes no predictions for observations",
          "[view][export][compare]") {
  const auto left_out = [](std::size_t i, const char* id, const char* name) {
    return view::SkippedMember{.slot = slot(i),
                               .station = named(id, name),
                               .why = view::OnlyPredictions{}};
  };
  auto chart = compare_chart(
      {member(gauge("8729840", "Pensacola"), tide_only()),
       member(gauge("8761724", "Grand Isle"), level_on(VerticalDatum::mllw)),
       member(gauge("8735180", "Dauphin Island"), tide_only())});
  const std::vector tides{left_out(0, "8729840", "Pensacola"),
                          left_out(2, "8735180", "Dauphin Island")};
  for (const SeriesChoice series : {SeriesChoice::shown, SeriesChoice::all}) {
    const auto request = asking(DataFormat::imeds, series, RangeChoice::whole);
    chart.measure = view::SeriesMeasure::observed;
    auto observed = chart;
    const auto planned = view::plan_export(request, observed);
    REQUIRE(planned.has_value());
    CHECK(planned->notes() == view::MemberNotes{.skipped = tides,
                                                .stand_ins = {},
                                                .out_of_view = {}});
    CHECK(planned_tables(planned).front().size() == 1);

    // With nothing else it is refused, and says why.
    observed.members.at(1) = std::nullopt;
    CHECK(problem_of<view::NothingToExport>(
              view::plan_export(request, observed)) ==
          view::NothingToExport{.why = view::NothingReason::only_predictions,
                                .skipped = tides});
    // Predictions asked for are the user's own choice.
    observed.measure = view::SeriesMeasure::predicted;
    CHECK(view::plan_export(request, observed).has_value());
  }
}

TEST_CASE("a file's name says that all it has are predictions or residuals",
          "[view][export]") {
  const auto name = [](const view::ExportRequest& request,
                       const view::ExportSnapshot& snapshot) {
    const auto planned = view::plan_export(request, snapshot);
    REQUIRE(planned.has_value());
    return planned->file_name();
  };
  const view::DataExport csv = shown_as(DataFormat::csv);
  auto chart =
      compare_chart({member(gauge("8761724", "Grand Isle"), tide_gauge()),
                     member(gauge("8729840", "Pensacola"), tide_gauge())});
  CHECK(name(csv, chart) == "compare-2-stations-20261001-20261001.csv");
  chart.measure = view::SeriesMeasure::predicted;
  CHECK(name(csv, chart) ==
        "compare-2-stations-predicted-20261001-20261001.csv");
  CHECK(name(view::ImageExport{ImageFormat::png}, chart) ==
        "compare-2-stations-predicted-20261001-20261003.png");
  CHECK(name(asking(DataFormat::csv, SeriesChoice::all, RangeChoice::whole),
             chart) == "compare-2-stations-20261001-20261001.csv");
  chart.measure = view::SeriesMeasure::residual;
  CHECK(name(shown_as(DataFormat::imeds), chart) ==
        "compare-2-stations-residual-20261001-20261001.imeds");
  // Nothing but stand-ins.
  CHECK(name(csv, compare_chart(
                      {member(gauge("8729840", "Pensacola"), tide_only())})) ==
        "compare-1-station-predicted-20261001-20261001.csv");

  // A station's file goes by its shown series.
  auto station =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  REQUIRE(station.series.size() == 3);
  station.series[0].shown = false;
  CHECK(name(csv, station) ==
        "noaa_coops-8761724-predicted-20261001-20261001.csv");
  station.series[1].shown = false;
  station.series[2].shown = true;
  CHECK(name(csv, station) ==
        "noaa_coops-8761724-residual-20261001-20261001.csv");
}

TEST_CASE("an image names the members without a value in its window",
          "[view][export][compare]") {
  // Three hours of each, the second's a day later.
  auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), level_on(VerticalDatum::mllw)),
       member(gauge("8729840", "Pensacola"),
              {hourly(observed_at(VerticalDatum::mllw), {1.0, std::nullopt},
                      t0 + 24h)})});
  const auto out_of_view = [&chart](const view::ExportRequest& request) {
    const auto planned = view::plan_export(request, chart);
    REQUIRE(planned.has_value());
    CHECK(planned->notes().skipped.empty());
    return planned->notes().out_of_view;
  };
  const view::ImageExport png{ImageFormat::png};
  CHECK(out_of_view(png).empty());
  chart.window = core::TimeRange::make(t0, t0 + 3h).value();
  CHECK(out_of_view(png) == std::vector{member_in(1, "8729840", "Pensacola")});
  // A row without a value draws nothing.
  chart.window = core::TimeRange::make(t0 + 25h, t0 + 26h).value();
  CHECK(out_of_view(png).size() == 2);
  // A data file of that window leaves them out, which says it.
  CHECK(out_of_view(shown_as(DataFormat::csv)).empty());
}

// ---- Members left out ----

TEST_CASE("members without series are left out, with the reason",
          "[view][export]") {
  auto chart = compare_chart(
      {waiting(named("8761724", "Grand Isle"), view::NotReady::loading),
       member(gauge("8729840", "Pensacola"), level_on(VerticalDatum::mllw)),
       member(project_station("quiet", "Quiet"),
              {hourly(observed_at(VerticalDatum::mllw), {})}),
       waiting(named("8729108", "Panama City"), view::NotReady::loading,
               false)});
  // A gap in the slots: E left, F came. D, hidden while it loads, was the
  // user's choice.
  chart.members.at(5) = waiting(named("8771450", ""), view::NotReady::unlisted);
  const std::vector<view::SkippedMember> expected{
      {.slot = slot(0),
       .station = named("8761724", "Grand Isle"),
       .why = view::NotReady::loading},
      {.slot = slot(2),
       .station = named("quiet", "Quiet"),
       .why = view::NoSamples{}},
      {.slot = slot(5),
       .station = named("8771450", ""),
       .why = view::NotReady::unlisted}};
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(planned.has_value());
  CHECK(std::ranges::equal(planned->notes().skipped, expected));

  // Without the one that is ready, the same reasons say why there is nothing.
  chart.members.at(1) = std::nullopt;
  const auto nothing = problem_of<view::NothingToExport>(
      view::plan_export(shown_as(DataFormat::csv), chart));
  CHECK(nothing.skipped == expected);
  CHECK(nothing.why == view::NothingReason::members_left_out);
}

TEST_CASE("a member whose station has no data in the range has no samples",
          "[view][export]") {
  // It answered, so its download did not fail and nothing is still to come.
  auto chart = compare_chart(
      {view::CompareMember{
           .state =
               view::WaitingMember{.station = named("8761724", "Grand Isle"),
                                   .why = view::NoSamples{}},
           .shown = true},
       member(gauge("8729840", "Pensacola"), level_on(VerticalDatum::mllw))});
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(planned.has_value());
  CHECK(std::ranges::equal(planned->notes().skipped,
                           std::vector<view::SkippedMember>{
                               {.slot = slot(0),
                                .station = named("8761724", "Grand Isle"),
                                .why = view::NoSamples{}}}));
  chart.members.at(1) = std::nullopt;
  CHECK(problem_of<view::NothingToExport>(
            view::plan_export(shown_as(DataFormat::csv), chart))
            .why == view::NothingReason::no_samples);
}

TEST_CASE("a comparison's whole chart ends where the chart does",
          "[view][export][compare]") {
  // A gauge's data and a file's, which go on after the chart's three hours; and
  // a file's that are all of ten days later.
  const auto from = [](core::Time begin, std::size_t count) {
    return std::vector{hourly_samples(
        observed_at(VerticalDatum::mllw),
        std::vector(count, core::finite_or_missing(1.0)), begin)};
  };
  auto chart = compare_chart(
      {member(gauge("8729840", "Pensacola"), from(t0, 3)),
       member(gauge("8761724", "Grand Isle"), from(t0, 48)),
       member(gauge("8735180", "Dauphin Island"), from(t0 + 240h, 5))});
  chart.window = core::TimeRange::make(t0, t0 + 1h).value();
  const std::vector<view::SkippedMember> elsewhere{
      {.slot = slot(2),
       .station = named("8735180", "Dauphin Island"),
       .why = view::NoSamples{}}};
  const auto rows = [&] {
    std::size_t count = 0;
    for (const auto& table : tables_of(
             data_of(view::plan_export(shown_as(DataFormat::csv), chart)))) {
      for (std::size_t i = 0; i < table.stations().size(); ++i) {
        count += table.times(core::StationIndex{i}).size();
      }
    }
    return count;
  };
  // Files' stations alone: all they have.
  CHECK(rows() == 3 + 48 + 5);

  chart.span = core::TimeRange::make(t0, t0 + 3h).value();
  CHECK(rows() == 3 + 3);
  for (const view::ExportRequest& request :
       {view::ExportRequest{shown_as(DataFormat::csv)},
        view::ExportRequest{view::ImageExport{ImageFormat::png}}}) {
    const auto planned = view::plan_export(request, chart);
    REQUIRE(planned.has_value());
    CHECK(std::ranges::equal(planned->notes().skipped, elsewhere));
  }
  CHECK(view::plan_export(shown_as(DataFormat::csv), chart)
            ->file_name()
            .contains("20261001-20261001"));
}

TEST_CASE("a hidden member that sits out was not asked for", "[view][export]") {
  const auto chart =
      compare_chart({member(gauge("8761724", "Grand Isle"), tide_gauge()),
                     member(project_station("wave", "Buoy"),
                            {hourly(wave_height, {1.0})}, false)},
                    view::SeriesMeasure::predicted);
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(planned.has_value());
  CHECK(planned->notes().skipped.empty());
}

TEST_CASE("nothing to export says why", "[view][export]") {
  using enum view::NothingReason;
  const auto why = [](const view::ExportRequest& request,
                      const view::ExportSnapshot& snapshot) {
    return problem_of<view::NothingToExport>(
               view::plan_export(request, snapshot))
        .why;
  };
  const view::DataExport csv = shown_as(DataFormat::csv);
  const view::DataExport in_window{.format = DataFormat::csv,
                                   .series = SeriesChoice::shown,
                                   .range = RangeChoice::window};
  const view::ImageExport png{ImageFormat::png};
  const auto a = gauge("8761724", "Grand Isle");
  const auto empty = hourly(observed_at(VerticalDatum::mllw), {});

  SECTION("a station") {
    auto chart = station_chart(a, display_of(tide_gauge()));
    chart.window = core::TimeRange::make(t0 + 3h, t0 + 4h).value();
    CHECK(why(in_window, chart) == no_samples);
    chart.window = std::nullopt;
    CHECK(why(in_window, chart) == no_window);
    for (view::ChartedSeries& s : chart.series) {
      s.shown = false;
    }
    CHECK(why(csv, chart) == all_hidden);
    CHECK(why(in_window, chart) == all_hidden);
    CHECK(why(png, chart) == all_hidden);
    chart.series.clear();
    CHECK(why(csv, chart) == nothing_there);
    CHECK(why(png, chart) == nothing_there);
    CHECK(why(csv, station_chart(a, display_of({empty}))) == no_samples);
  }
  SECTION("a compare set") {
    CHECK(why(csv, compare_chart({})) == nothing_there);
    const auto loading =
        waiting(named("8729840", "Pensacola"), view::NotReady::loading);
    auto hidden = loading;
    hidden.shown = false;
    CHECK(why(csv, compare_chart({member(a, tide_gauge(), false), hidden})) ==
          members_hidden);
    CHECK(why(csv, compare_chart({member(a, {empty}), loading})) ==
          members_left_out);
    CHECK(why(png, compare_chart({loading})) == members_left_out);
    auto chart = compare_chart({member(a, {empty})});
    CHECK(why(csv, chart) == no_samples);
    chart.window = std::nullopt;
    CHECK(why(in_window, chart) == no_window);
    CHECK(why(csv, chart) == no_samples);
  }
}

TEST_CASE("an all-Missing series is written, an empty one is not",
          "[view][export]") {
  const auto chart_of = [](const Values& values) {
    return station_chart(
        gauge("8761724", "Grand Isle"),
        display_of({hourly(observed_at(VerticalDatum::mllw), values)}));
  };
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::station_netcdf}) {
    const auto missing =
        view::plan_export(shown_as(format), chart_of({std::nullopt}));
    CHECK(tables_of(data_of(missing)).front().total_samples() == 1);
    problem_of<view::NothingToExport>(
        view::plan_export(shown_as(format), chart_of({})));
  }
  // An image shows an empty chart as the user sees it.
  CHECK(view::plan_export(view::ImageExport{ImageFormat::pdf}, chart_of({}))
            .has_value());
}

// ---- Refusals ----

TEST_CASE("each refusal names the stations it is about", "[view][export]") {
  const auto a = gauge("8761724", "Grand Isle");
  const auto b = gauge("8729840", "Pensacola");
  const auto on_mllw = level_on(VerticalDatum::mllw);

  SECTION("one id twice") {
    // The gauge, and the same gauge from a file.
    const auto chart =
        compare_chart({member(a, on_mllw), member(b, on_mllw),
                       member(project_station("8761724", "GI"), on_mllw)});
    for (const DataFormat format :
         {DataFormat::csv, DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK(problem_of<view::DuplicateStation>(
                view::plan_export(shown_as(format), chart)) ==
            view::DuplicateStation{.station = key("8761724"),
                                   .first = slot(0),
                                   .second = slot(2)});
    }
  }
  SECTION("one id on two datums: a CSV tells its rows apart") {
    const auto chart = compare_chart(
        {member(a, on_mllw), member(project_station("8761724", "GI"),
                                    level_on(VerticalDatum::msl))});
    CHECK(view::plan_export(shown_as(DataFormat::csv), chart).has_value());
    problem_of<view::DuplicateStation>(
        view::plan_export(shown_as(DataFormat::station_netcdf), chart));
  }
  SECTION("one id and two quantities that a CSV writes alike") {
    const auto named = [](std::string_view standard_name) {
      return std::vector{
          hourly({.quantity = generic("depth", standard_name)}, {1.0})};
    };
    const auto chart =
        compare_chart({member(project_station("x", "X"), named("a")),
                       member(project_station("x", "X", 1), named("b"))});
    problem_of<view::DuplicateStation>(
        view::plan_export(shown_as(DataFormat::csv), chart));
  }
  SECTION("one quantity twice at a station") {
    const auto chart = station_chart(
        a, display_of({on_mllw.front(), level_on(VerticalDatum::msl).front()}));
    CHECK(problem_of<io::DuplicateQuantity>(
              view::plan_export(shown_as(DataFormat::csv), chart)) ==
          io::DuplicateQuantity{.station = key("8761724"),
                                .quantity = Quantity::water_level});
  }
  SECTION("IMEDS of a station with two series") {
    const auto chart = station_chart(a, display_of(tide_gauge()));
    CHECK(problem_of<view::ImedsOneSeriesPerStation>(
              view::plan_export(shown_as(DataFormat::imeds), chart)) ==
          view::ImedsOneSeriesPerStation{.station = key("8761724")});
  }
  SECTION("IMEDS of two quantities") {
    const auto chart = compare_chart(
        {member(a, on_mllw), member(b, {hourly(wave_height, {1.0})})});
    CHECK(problem_of<view::ImedsOneQuantity>(
              view::plan_export(shown_as(DataFormat::imeds), chart)) ==
          view::ImedsOneQuantity{.station = key("8729840"),
                                 .found = Quantity::wave_height,
                                 .first_station = key("8761724"),
                                 .expected = Quantity::water_level});
  }
  SECTION("two datums") {
    const auto chart = compare_chart(
        {member(a, on_mllw), member(b, level_on(VerticalDatum::navd88))});
    const io::DatumConflict conflict{.station = key("8729840"),
                                     .quantity = Quantity::water_level,
                                     .found = VerticalDatum::navd88,
                                     .first_station = key("8761724"),
                                     .expected = VerticalDatum::mllw};
    for (const DataFormat format :
         {DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK(problem_of<io::DatumConflict>(
                view::plan_export(shown_as(format), chart)) == conflict);
    }
  }
  SECTION("units that do not convert") {
    const Kind depth{.quantity = generic("depth")};
    Kind no_unit = depth;
    no_unit.unit = std::nullopt;
    const auto chart = compare_chart({member(a, {hourly(depth, {1.0})}),
                                      member(b, {hourly(no_unit, {1.0})})});
    const io::UnitConflict conflict{.station = key("8729840"),
                                    .quantity = generic("depth"),
                                    .found = std::nullopt,
                                    .first_station = key("8761724"),
                                    .expected = LengthUnit::meter};
    for (const DataFormat format :
         {DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK(problem_of<io::UnitConflict>(
                view::plan_export(shown_as(format), chart)) == conflict);
    }
  }
  SECTION("two quantities of one token") {
    const auto chart = compare_chart(
        {member(a, {hourly({.quantity = generic("depth", "a")}, {1.0})}),
         member(b, {hourly({.quantity = generic("depth", "b")}, {1.0})})});
    for (const DataFormat format :
         {DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK(problem_of<io::QuantityConflict>(
                view::plan_export(shown_as(format), chart)) ==
            io::QuantityConflict{.station = key("8729840"),
                                 .token = "depth",
                                 .first_station = key("8761724")});
    }
    CHECK(view::plan_export(shown_as(DataFormat::csv), chart).has_value());
  }
  SECTION("a station without a position") {
    const auto chart =
        station_chart(unlisted_gauge("8761724"), display_of({on_mllw}));
    for (const DataFormat format :
         {DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK(problem_of<view::NoPosition>(
                view::plan_export(shown_as(format), chart)) ==
            view::NoPosition{.station = key("8761724")});
    }
    // A CSV has none, and neither has an image.
    const auto csv = view::plan_export(shown_as(DataFormat::csv), chart);
    CHECK(
        io::format_csv(tables_of(data_of(csv))).contains("\r\n8761724,,2026"));
    CHECK(view::plan_export(view::ImageExport{ImageFormat::png}, chart)
              .has_value());
  }
}

namespace {

/// The members of the sets below: each breaks another rule with some other.
/// No two write the same numbers.
std::vector<view::CompareMember> member_pool() {
  Kind unitless = observed_at(VerticalDatum::mllw);
  unitless.unit = std::nullopt;
  const Kind mllw = observed_at(VerticalDatum::mllw);
  const Kind msl = observed_at(VerticalDatum::msl);
  const auto x = project_station("x", "X");
  const auto y = project_station("y", "Y", 1);
  const auto z = project_station("z", "Z", 2);
  const auto depth = [](std::string_view name, std::string label,
                        double value) {
    return hourly(
        {.quantity = generic("depth", name), .label = std::move(label)},
        {value});
  };
  return {member(x, {hourly_samples(mllw, {sample(1.0), core::Dry{},
                                           core::Missing{}, sample(1.5)})}),
          member(y, {hourly(mllw, {2.0, 2.5}, t0 + 30min)}),
          member(z, {hourly(msl, {3.0})}),
          member(x, {hourly(msl, {4.0})}),
          member(z, {hourly(unitless, {5.0})}),
          member(y, {hourly(wave_height, {6.0})}),
          member(z, {depth("a", "", 7.0)}),
          member(y, {depth("b", "", 8.0)}),
          member(x, {depth("a", "One", 9.0)}),
          member(z, {depth("a", "Other", 10.0)}),
          member(x, {depth("a", "", 11.0), depth("a", "", 11.5)}),
          member(y, tide_gauge()),
          member(z, {hourly(mllw, {}), hourly(wave_height, {12.0})}),
          member(x, {hourly(mllw, {std::nullopt})})};
}

/// The stations and columns that the request writes in `format`, straight
/// from the members.
std::vector<io::StationColumns> chosen_columns(
    const std::vector<view::CompareMember>& members, SeriesChoice choice,
    DataFormat format) {
  std::vector<io::StationColumns> stations;
  for (const view::CompareMember& m : members) {
    const auto& ready = std::get<view::ReadyMember>(m.state);
    std::vector<core::TimeSeries> columns;
    for (const view::ShownSeries& s : ready.display->series) {
      columns.push_back(s.series());
      if (choice == SeriesChoice::shown) {
        break;  // Observed is the first of each member of the pool
      }
    }
    std::erase_if(columns, [format](const core::TimeSeries& s) {
      return format == DataFormat::imeds
                 ? std::ranges::none_of(s.samples(), &core::Sample::is_value)
                 : s.samples().empty();
    });
    if (not columns.empty()) {
      stations.push_back(
          {.station = in_a_file(ready.station), .columns = std::move(columns)});
    }
  }
  return stations;
}

/// The rows of a CSV, sorted: its tables' order aside.
std::vector<std::string> sorted_rows(std::string_view csv) {
  auto rows = csv | std::views::split(std::string_view{"\r\n"}) |
              std::views::drop(1) | std::views::transform([](const auto& row) {
                return std::string{row.begin(), row.end()};
              });
  std::vector<std::string> sorted;
  std::ranges::copy_if(rows, std::back_inserter(sorted),
                       [](const std::string& row) { return not row.empty(); });
  std::ranges::sort(sorted);
  return sorted;
}

/// The rows a CSV must have, each series written alone; nullopt when two
/// series' rows would read alike, or a member has a token twice.
std::optional<std::vector<std::string>> expected_rows(
    const std::vector<io::StationColumns>& stations) {
  std::set<io::CsvRowKey> keys;
  std::string text = "header\r\n";
  for (const io::StationColumns& s : stations) {
    std::set<std::string_view> tokens;
    for (const core::TimeSeries& c : s.columns) {
      if (not tokens.insert(core::token(c.meta().quantity())).second or
          not keys.insert(io::csv_row_key(s.station.id, c.meta())).second) {
        return std::nullopt;
      }
      const auto alone =
          io::assemble({{.station = s.station, .columns = {c}}}).value();
      const std::string csv = io::format_csv(alone.table);
      text += csv.substr(csv.find("\r\n") + 2);
    }
  }
  return sorted_rows(text);
}

/// What is wrong with what `planned` makes of `stations` in `format`; empty
/// when it is right: refused when the file cannot hold them, asked of io's
/// assemble and writers, else the very table they make.
std::string fault_of(const Planned& planned, DataFormat format,
                     const std::vector<io::StationColumns>& stations) {
  const auto verdict = [&](bool holds) {
    return holds == planned.has_value() ? ""
                                        : (holds ? "refused what it can hold"
                                                 : "planned the impossible");
  };
  if (stations.empty()) {
    return verdict(false);
  }
  if (format == DataFormat::csv) {
    const auto rows = expected_rows(stations);
    std::string verdict_now = verdict(rows.has_value());
    if (not verdict_now.empty() or not rows) {
      return verdict_now;
    }
    // format_csv asserts that the rows of the tables are told apart.
    const auto tables = tables_of(std::get<view::DataPlan>(planned->task()));
    return sorted_rows(io::format_csv(tables)) == *rows ? "" : "other rows";
  }
  const auto made = io::assemble(stations);
  const bool holds =
      made.has_value() and
      (format == DataFormat::imeds
           ? io::format_imeds(made->table).has_value()
           : io::validate_station_netcdf(made->table, {}).has_value());
  std::string verdict_now = verdict(holds);
  if (not verdict_now.empty() or not planned) {
    return verdict_now;
  }
  const auto tables = tables_of(std::get<view::DataPlan>(planned->task()));
  return tables.size() == 1 and tables.front() == made->table ? ""
                                                              : "another table";
}

}  // namespace

TEST_CASE("a file is refused, or holds exactly what the members have",
          "[view][export]") {
  // Every set of one to three members of the pool.
  const auto pool = member_pool();
  const std::size_t n = pool.size();
  std::size_t plans = 0;
  std::size_t refusals = 0;
  std::vector<std::string> faults;
  for (std::size_t i = 0; i < n * (n + 1) * (n + 1); ++i) {
    std::vector<std::size_t> set{i % n};
    for (const std::size_t j : {(i / n) % (n + 1), i / (n * (n + 1))}) {
      if (j < n) {
        set.push_back(j);
      }
    }
    const auto members =
        core::to_vector(set | std::views::transform(
                                  [&pool](std::size_t j) { return pool[j]; }));
    for (const SeriesChoice choice : {SeriesChoice::shown, SeriesChoice::all}) {
      for (const DataFormat format :
           {DataFormat::csv, DataFormat::imeds, DataFormat::station_netcdf}) {
        const auto planned = view::plan_export(
            asking(format, choice, RangeChoice::whole), compare_chart(members));
        ++(planned ? plans : refusals);
        const std::string fault =
            fault_of(planned, format, chosen_columns(members, choice, format));
        if (not fault.empty()) {
          std::string name;
          for (const std::size_t j : set) {
            name += std::format("{} ", j);
          }
          faults.push_back(
              std::format("pool members {}{}, format {}: {}", name,
                          choice == SeriesChoice::all ? "all" : "shown",
                          static_cast<int>(format), fault));
        }
      }
    }
  }
  CAPTURE(faults.size());  // the first is named
  if (not faults.empty()) {
    FAIL_CHECK(faults.front());
  }
  CHECK(plans > 1000);
  CHECK(refusals > 1000);
}

TEST_CASE("of two problems the earlier one is reported", "[view][export]") {
  const auto a = gauge("8761724", "Grand Isle");
  const auto b = gauge("8729840", "Pensacola");
  const auto again = project_station("8761724", "GI");
  const auto mllw = hourly(observed_at(VerticalDatum::mllw), {1.0});
  const auto msl = hourly(observed_at(VerticalDatum::msl), {1.0});
  Kind unitless_kind = observed_at(VerticalDatum::msl);
  unitless_kind.unit = std::nullopt;
  const auto unitless = hourly(unitless_kind, {1.0});
  const auto waves = hourly(wave_height, {1.0});
  const auto depth_a = hourly({.quantity = generic("depth", "a")}, {1.0});
  Kind depth_b{.quantity = generic("depth", "b")};
  depth_b.datum = VerticalDatum::msl;

  const auto all = [](DataFormat format, std::vector<view::CompareMember> set) {
    return view::plan_export(view::DataExport{.format = format,
                                              .series = SeriesChoice::all,
                                              .range = RangeChoice::whole},
                             compare_chart(std::move(set)));
  };
  // Each set has the problem named and the next one of its format.
  problem_of<view::DuplicateStation>(
      all(DataFormat::imeds, {member(a, {mllw, msl}), member(again, {mllw})}));
  problem_of<io::DuplicateQuantity>(
      all(DataFormat::imeds, {member(a, {mllw, msl}), member(b, {mllw})}));
  problem_of<view::ImedsOneSeriesPerStation>(
      all(DataFormat::imeds, {member(a, {mllw, waves}), member(b, {mllw})}));
  problem_of<view::ImedsOneQuantity>(
      all(DataFormat::imeds, {member(a, {mllw}), member(b, {msl}),
                              member(project_station("w", "W"), {waves})}));
  problem_of<io::DatumConflict>(
      all(DataFormat::imeds, {member(a, {mllw}), member(b, {unitless})}));
  // Two names that stay one, and before them two units that do not convert.
  const auto x = project_station("a b", "X");
  const auto x_again = project_station("a_b", "X", 1);
  const Kind celsius{.quantity = generic("depth"),
                     .unit = core::TemperatureUnit::celsius};
  const auto depth_c = hourly(celsius, {1.0});
  const auto depth_m = hourly({.quantity = generic("depth")}, {1.0});
  problem_of<io::UnitConflict>(all(
      DataFormat::imeds, {member(x, {depth_c}), member(x_again, {depth_m})}));
  // ... and after them a time that IMEDS cannot write.
  const core::Time year_10000{
      std::chrono::sys_days{std::chrono::year{10000} / 1 / 1}};
  const auto late = hourly(observed_at(VerticalDatum::mllw), {1.0}, year_10000);
  problem_of<view::ImedsOneName>(
      all(DataFormat::imeds, {member(x, {late}), member(x_again, {late})}));

  const auto nowhere = unlisted_gauge("8761724");
  problem_of<view::DuplicateStation>(
      all(DataFormat::station_netcdf,
          {member(nowhere, {mllw}), member(again, {mllw})}));
  problem_of<view::NoPosition>(
      all(DataFormat::station_netcdf, {member(nowhere, {mllw, msl})}));
  problem_of<io::DuplicateQuantity>(all(
      DataFormat::station_netcdf, {member(a, {depth_a, hourly(depth_b, {1.0})}),
                                   member(b, {hourly(depth_b, {1.0})})}));
  problem_of<io::QuantityConflict>(all(
      DataFormat::station_netcdf,
      {member(a, {depth_a, mllw}), member(b, {msl, hourly(depth_b, {1.0})})}));
  problem_of<io::DatumConflict>(all(
      DataFormat::station_netcdf, {member(a, {mllw}), member(b, {unitless})}));
  problem_of<io::UnitConflict>(all(DataFormat::station_netcdf,
                                   {member(a, {unitless}), member(b, {msl})}));
}

// ---- What the files say ----

TEST_CASE("a compare CSV has every member's samples, unit and datum",
          "[view][export]") {
  const auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"),
              {hourly_samples(observed_at(VerticalDatum::mllw),
                              {sample(1.25), core::Missing{}, core::Dry{}})}),
       member(project_station("buoy", "Buoy, west"),
              {hourly({.quantity = Quantity::wind_speed,
                       .unit = core::SpeedUnit::meter_per_second},
                      {-0.5})}),
       member(project_station("river", "River"),
              {hourly(observed_at(VerticalDatum::navd88), {3.0}, t0 + 90min)}),
       member(gauge("8729840", "Pensacola"),
              {hourly(observed_at(VerticalDatum::mllw), {4.0})})});
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  const mov::test::ScratchDir dir;
  REQUIRE(planned.has_value());
  const auto path = dir / planned->file_name();
  REQUIRE(io::write_csv(path, tables_of(data_of(planned))).has_value());
  CHECK(mov::test::file_text(path) ==
        "station_id,station_name,time_utc,quantity,value,status,unit,datum\r\n"
        "8761724,Grand Isle,2026-10-01T00:00:00.000Z,water_level,1.250000,"
        "value,m,MLLW\r\n"
        "8761724,Grand Isle,2026-10-01T01:00:00.000Z,water_level,,missing,m,"
        "MLLW\r\n"
        "8761724,Grand Isle,2026-10-01T02:00:00.000Z,water_level,,dry,m,"
        "MLLW\r\n"
        "8729840,Pensacola,2026-10-01T00:00:00.000Z,water_level,4.000000,"
        "value,m,MLLW\r\n"
        "buoy,\"Buoy, west\",2026-10-01T00:00:00.000Z,wind_speed,-0.500000,"
        "value,m/s,\r\n"
        "river,River,2026-10-01T01:30:00.000Z,water_level,3.000000,value,m,"
        "NAVD88\r\n");
}

TEST_CASE("a compare set on one datum reads back from one table",
          "[view][export]") {
  Kind stage = observed_at(VerticalDatum::mllw);
  stage.quantity = generic("stage");
  const std::vector<core::Sample> first{sample(1.0), core::Missing{},
                                        core::Dry{}, sample(-3.5)};
  const auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), {hourly_samples(stage, first)}),
       member(gauge("8729840", "Pensacola"),
              {hourly(stage, {4.0, 5.0}, t0 + 30min)})});
  const mov::test::ScratchDir dir;
  /// Station `i` of the file as (time, sample) pairs.
  const auto rows = [](const core::StationTable& table, std::size_t i) {
    std::vector<std::pair<core::Time, core::Sample>> all;
    std::ranges::transform(
        table.times(core::StationIndex{i}),
        table.column(core::StationIndex{i}, core::ColumnIndex{0}),
        std::back_inserter(all),
        [](core::Time t, core::Sample s) { return std::pair{t, s}; });
    return all;
  };
  using Rows = std::vector<std::pair<core::Time, core::Sample>>;
  const Rows second{{t0 + 30min, sample(4.0)}, {t0 + 90min, sample(5.0)}};

  SECTION("station netCDF") {
    const auto planned =
        view::plan_export(shown_as(DataFormat::station_netcdf), chart);
    const auto table = tables_of(data_of(planned)).front();
    const auto path = dir / planned->file_name();
    REQUIRE(io::write_station_netcdf(
                path, table, {}, std::chrono::floor<std::chrono::seconds>(t0))
                .has_value());
    const auto read = io::read_station_netcdf(path, io::AllStations{}, {});
    REQUIRE(read.has_value());
    REQUIRE(read->value.table.size() == 2);
    CHECK(read->value.table.schema().front().datum() == VerticalDatum::mllw);
    CHECK(rows(read->value.table, 0) == Rows{{t0, first[0]},
                                             {t0 + 1h, first[1]},
                                             {t0 + 2h, first[2]},
                                             {t0 + 3h, first[3]}});
    CHECK(rows(read->value.table, 1) == second);
  }
  SECTION("IMEDS") {
    const auto planned = view::plan_export(shown_as(DataFormat::imeds), chart);
    const auto table = tables_of(data_of(planned)).front();
    const auto path = dir / planned->file_name();
    REQUIRE(io::write_imeds(path, table).has_value());
    const auto read = io::read_imeds(path, {});
    REQUIRE(read.has_value());
    CHECK(read->value.header.datum == VerticalDatum::mllw);
    REQUIRE(read->value.table.size() == 2);
    CHECK(rows(read->value.table, 0) ==
          Rows{{t0, first[0]}, {t0 + 3h, first[3]}});
    CHECK(rows(read->value.table, 1) == second);
  }
}

TEST_CASE("one table converts to its first station's unit", "[view][export]") {
  // Not converted for display (display_series would bring both to m/s).
  const auto speed_in = [](core::SpeedUnit unit, double value) {
    return std::make_shared<const view::DisplayedSeries>(view::DisplayedSeries{
        .series = {view::ShownSeries::make(
            hourly({.quantity = generic("drift"), .unit = unit}, {value}),
            view::SeriesRole::other, 0)},
        .residual_error = std::nullopt,
        .tiles = {},
        .values = 1,
        .interval = std::nullopt});
  };
  const auto in = [&](view::ExportStation station, core::SpeedUnit unit,
                      double value) {
    return view::CompareMember{
        .state = view::ReadyMember{.station = std::move(station),
                                   .display = speed_in(unit, value)},
        .shown = true};
  };
  const auto chart = compare_chart(
      {in(project_station("a", "A"), core::SpeedUnit::meter_per_second, 1.0),
       in(project_station("b", "B", 1), core::SpeedUnit::kilometer_per_hour,
          3.6)});
  for (const DataFormat format :
       {DataFormat::imeds, DataFormat::station_netcdf}) {
    const auto table =
        tables_of(data_of(view::plan_export(shown_as(format), chart))).front();
    CHECK(table.schema().front().unit() ==
          core::Unit{core::SpeedUnit::meter_per_second});
    const auto value =
        table.column(core::StationIndex{1}, core::ColumnIndex{0}).front();
    CHECK(std::abs(value.value().value_or(0.0) - 1.0) < 1e-12);
  }
  CHECK(planned_tables(view::plan_export(shown_as(DataFormat::csv), chart))
            .size() == 2);
}

// ---- What a file can say ----

namespace {

/// The stations of the IMEDS file `planned` writes, by the names it gives
/// them, with their values.
std::vector<std::pair<std::string, std::vector<double>>> written_imeds(
    const Planned& planned) {
  const mov::test::ScratchDir dir;
  const auto path = dir / "out.imeds";
  REQUIRE(io::write_imeds(path, tables_of(data_of(planned)).front()));
  const auto read = io::read_imeds(path, {});
  REQUIRE(read.has_value());
  std::vector<std::pair<std::string, std::vector<double>>> stations;
  const core::StationTable& table = read->value.table;
  for (const core::StationIndex i : table.stations()) {
    auto& [name, values] = stations.emplace_back();
    name = table.station(i).id.view();
    for (const core::Sample& s : table.column(i, core::ColumnIndex{0})) {
      values.push_back(s.value().value_or(-1.0));
    }
  }
  return stations;
}

view::CompareMember level_of(view::ExportStation station, double value) {
  return member(std::move(station),
                {hourly(observed_at(VerticalDatum::mllw), {value})});
}

}  // namespace

TEST_CASE("IMEDS stations of one name are told apart by their ids",
          "[view][export]") {
  const auto imeds = shown_as(DataFormat::imeds);
  SECTION("a model point named after its gauge") {
    const auto planned = view::plan_export(
        imeds,
        compare_chart({level_of(gauge("8724580", "Key West"), 1.0),
                       level_of(project_station("model-17", "Key West"), 9.0),
                       level_of(gauge("8729840", "Pensacola"), 4.0)}));
    CHECK(written_imeds(planned) ==
          std::vector<std::pair<std::string, std::vector<double>>>{
              {"Key_West_8724580", {1.0}},
              {"Key_West_model-17", {9.0}},
              {"Pensacola", {4.0}}});
  }
  SECTION("names that differ in what the file cannot write") {
    const auto planned = view::plan_export(
        imeds, compare_chart({level_of(project_station("b1", "Bay, A"), 1.0),
                              level_of(project_station("b2", "Bay A"), 2.0)}));
    CHECK(written_imeds(planned) ==
          std::vector<std::pair<std::string, std::vector<double>>>{
              {"Bay_A_b1", {1.0}}, {"Bay_A_b2", {2.0}}});
  }
  SECTION("names that stay equal are refused") {
    CHECK(problem_of<view::ImedsOneName>(view::plan_export(
              imeds,
              compare_chart({level_of(project_station("a b", "X"), 1.0),
                             level_of(project_station("a_b", "X"), 2.0)}))) ==
          view::ImedsOneName{
              .name = "X_a_b", .first = key("a b"), .second = key("a_b")});
  }
  SECTION("an id that makes another's name puts the ids on every station") {
    const auto planned = view::plan_export(
        imeds, compare_chart({level_of(project_station("1", "Bay"), 1.0),
                              level_of(project_station("2", "Bay"), 2.0),
                              level_of(project_station("9", "Bay_1"), 9.0),
                              level_of(project_station("q", ""), 4.0)}));
    CHECK(written_imeds(planned) ==
          std::vector<std::pair<std::string, std::vector<double>>>{
              {"Bay_1", {1.0}},
              {"Bay_2", {2.0}},
              {"Bay_1_9", {9.0}},
              {"q", {4.0}}});
  }
  SECTION("a station without a name is its id") {
    CHECK(
        written_imeds(view::plan_export(
            imeds, compare_chart({level_of(project_station("q", ""), 2.0)}))) ==
        std::vector<std::pair<std::string, std::vector<double>>>{{"q", {2.0}}});
    // Also where that is another's name, which then gets its own id.
    CHECK(
        written_imeds(view::plan_export(
            imeds, compare_chart({level_of(project_station("p", "q"), 1.0),
                                  level_of(project_station("q", ""), 2.0)}))) ==
        std::vector<std::pair<std::string, std::vector<double>>>{{"q_p", {1.0}},
                                                                 {"q", {2.0}}});
  }
}

TEST_CASE("no station's data gets another station's label", "[view][export]") {
  const auto chart_of = [](const Kind& first, const Kind& second) {
    return compare_chart(
        {member(project_station("a", "A"), {hourly(first, {1.0})}),
         member(project_station("b", "B"), {hourly(second, {2.0})})});
  };
  SECTION("a generic quantity is what its label says") {
    Kind salinity{.quantity = generic("sensor1"), .unit = std::nullopt};
    Kind turbidity = salinity;
    salinity.label = "Salinity at surface";
    turbidity.label = "Turbidity";
    const auto chart = chart_of(salinity, turbidity);
    for (const DataFormat format :
         {DataFormat::imeds, DataFormat::station_netcdf}) {
      CHECK_FALSE(view::plan_export(shown_as(format), chart).has_value());
    }
    const auto csv = view::plan_export(shown_as(DataFormat::csv), chart);
    CHECK(tables_of(data_of(csv)).size() == 2);
  }
  SECTION("a registry quantity is written under its own name") {
    Kind gage = observed_at(VerticalDatum::stnd);
    Kind level = gage;
    gage.label = "Gage height";
    level.label = "Water level at the pier";
    const auto planned = view::plan_export(shown_as(DataFormat::station_netcdf),
                                           chart_of(gage, level));
    const mov::test::ScratchDir dir;
    const auto path = dir / "out.nc";
    REQUIRE(
        io::write_station_netcdf(path, tables_of(data_of(planned)).front(), {},
                                 std::chrono::floor<std::chrono::seconds>(t0)));
    const auto read = io::read_station_netcdf(path, io::AllStations{}, {});
    REQUIRE(read.has_value());
    CHECK(read->value.table.schema().front().label() ==
          core::info(Quantity::water_level).long_name);
  }
}

TEST_CASE("a series without a sample in the range is not written",
          "[view][export]") {
  const auto down = [] {
    return display_of({hourly(observed_at(VerticalDatum::mllw), {}),
                       hourly(predicted_at(VerticalDatum::mllw), {0.5, 1.5})});
  };
  SECTION("IMEDS of a gauge that is down holds its tide") {
    const auto planned =
        view::plan_export(shown_as(DataFormat::imeds),
                          station_chart(gauge("8761724", "GI"), down()));
    CHECK(written_imeds(planned) ==
          std::vector<std::pair<std::string, std::vector<double>>>{
              {"GI", {0.5, 1.5}}});
  }
  SECTION("CSV has no rows of observations nobody fetched") {
    const auto planned =
        view::plan_export(shown_as(DataFormat::csv),
                          station_chart(gauge("8761724", "GI"), down()));
    CHECK_FALSE(
        io::format_csv(tables_of(data_of(planned))).contains("missing"));
  }
  SECTION("a datum outside the window conflicts with nothing") {
    auto chart = compare_chart(
        {member(gauge("8761724", "GI"), level_on(VerticalDatum::mllw)),
         member(project_station("r", "River"),
                {hourly(observed_at(VerticalDatum::navd88), {1.0}, t0 + 24h),
                 hourly(wave_height, {2.0})})});
    chart.window = core::TimeRange::make(t0, t0 + 3h).value();
    CHECK(view::plan_export(asking(DataFormat::station_netcdf,
                                   SeriesChoice::all, RangeChoice::window),
                            chart)
              .has_value());
    CHECK_FALSE(view::plan_export(asking(DataFormat::station_netcdf,
                                         SeriesChoice::all, RangeChoice::whole),
                                  chart)
                    .has_value());
  }
}

TEST_CASE("an IMEDS file holds values, so its samples are its values",
          "[view][export]") {
  const auto chart_of = [](std::vector<core::Sample> samples) {
    return station_chart(
        gauge("8761724", "GI"),
        display_of({hourly_samples(observed_at(VerticalDatum::mllw),
                                   std::move(samples), t0 + 23h)}));
  };
  const core::Sample missing{core::Missing{}};
  const core::Sample dry{core::Dry{}};
  problem_of<view::NothingToExport>(view::plan_export(
      shown_as(DataFormat::imeds), chart_of({missing, dry, missing})));
  // The days are those of the rows: October 1, not the outage after it.
  const auto planned = view::plan_export(shown_as(DataFormat::imeds),
                                         chart_of({sample(1.0), missing, dry}));
  REQUIRE(planned.has_value());
  CHECK(planned->file_name() == "noaa_coops-8761724-20261001-20261001.imeds");
}

TEST_CASE("what a writer would refuse has no plan", "[view][export]") {
  const auto refused = [](DataFormat format, const Kind& kind, core::Time at) {
    return not view::plan_export(
                   shown_as(format),
                   station_chart(gauge("8761724", "GI"),
                                 display_of({hourly(kind, {1.0}, at)})))
                   .has_value();
  };
  Kind unitless = observed_at(VerticalDatum::mllw);
  unitless.unit = std::nullopt;
  CHECK(refused(DataFormat::station_netcdf, unitless, t0));
  CHECK_FALSE(refused(DataFormat::csv, unitless, t0));
  for (const std::string_view token : {"time", "lat", "obs"}) {
    CAPTURE(token);
    const Kind reserved{.quantity = generic(token)};
    CHECK(refused(DataFormat::station_netcdf, reserved, t0));
    CHECK_FALSE(refused(DataFormat::imeds, reserved, t0));
  }
  const Kind level = observed_at(VerticalDatum::mllw);
  const core::Time year_10000{
      std::chrono::sys_days{std::chrono::year{10000} / 1 / 1}};
  CHECK(refused(DataFormat::imeds, level, year_10000));
  CHECK_FALSE(refused(DataFormat::imeds, level, year_10000 - 1ms));
  CHECK_FALSE(refused(DataFormat::station_netcdf, level, year_10000));
  // A time no file holds.
  const core::Time far{std::chrono::milliseconds{core::max_abs_time_ms}};
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::imeds, DataFormat::station_netcdf}) {
    CHECK(refused(format, level, far + 1ms));
  }
  CHECK_FALSE(refused(DataFormat::csv, level, far));

  const auto why = [](DataFormat format, const Kind& kind, core::Time at) {
    return problem_of<io::FormatError>(view::plan_export(
        shown_as(format),
        station_chart(gauge("8761724", "GI"),
                      display_of({hourly(kind, {1.0}, at)}))));
  };
  CHECK(why(DataFormat::station_netcdf, unitless, t0) ==
        io::FormatError{.code = io::FormatErrc::noncanonical_unit,
                        .subject = "water_level"});
  CHECK(why(DataFormat::imeds, level, year_10000) ==
        io::FormatError{.code = io::FormatErrc::time_out_of_range,
                        .subject = "8761724"});
}

// ---- Names ----

TEST_CASE("a file is named after its stations and days", "[view][export]") {
  auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  const auto name = [](const view::ExportRequest& request,
                       const view::ExportSnapshot& snapshot) {
    const auto planned = view::plan_export(request, snapshot);
    REQUIRE(planned.has_value());
    return planned->file_name();
  };
  CHECK(name(shown_as(DataFormat::csv), chart) ==
        "noaa_coops-8761724-20261001-20261001.csv");
  CHECK(name(shown_as(DataFormat::station_netcdf), chart) ==
        "noaa_coops-8761724-20261001-20261001.nc");
  // An image is of the window, which ends where October 4 begins.
  CHECK(name(view::ImageExport{ImageFormat::png}, chart) ==
        "noaa_coops-8761724-20261001-20261003.png");

  const auto a =
      member(gauge("8761724", "Grand Isle"), level_on(VerticalDatum::mllw));
  const auto later =
      member(gauge("8729840", "Pensacola"),
             {hourly(observed_at(VerticalDatum::mllw), {1.0}, t0 + 48h)});
  CHECK(name(shown_as(DataFormat::imeds), compare_chart({a, later})) ==
        "compare-2-stations-20261001-20261003.imeds");
  CHECK(name(shown_as(DataFormat::csv), compare_chart({a})) ==
        "compare-1-station-20261001-20261001.csv");
}

TEST_CASE("an image needs a window, and its plan has it", "[view][export]") {
  // A file's station without a row: shown, and the chart spans no time.
  auto chart = station_chart(
      gauge("8761724", "Grand Isle"),
      display_of({hourly(observed_at(VerticalDatum::mllw), {}, t0)}));
  chart.window = std::nullopt;
  for (const ImageFormat format : {ImageFormat::png, ImageFormat::pdf}) {
    const view::ExportRequest request = view::ImageExport{format};
    CHECK(problem_of<view::NothingToExport>(view::plan_export(request, chart))
              .why == view::NothingReason::no_window);
    const core::TimeRange window = core::TimeRange::make(t0, t0 + 24h).value();
    auto with_window = chart;
    with_window.window = window;
    const auto planned = view::plan_export(request, with_window);
    REQUIRE(planned.has_value());
    const auto& image = std::get<view::ImagePlan>(planned->task());
    CHECK(image.format() == format);
    CHECK((image.window() == window));
  }
}

TEST_CASE("a day before the year 1000 keeps its digits", "[view][export]") {
  const auto on = [](std::chrono::sys_days day) {
    const auto chart = station_chart(
        gauge("8761724", "Grand Isle"),
        display_of({hourly(observed_at(VerticalDatum::mllw), {1.0}, day)}));
    const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
    REQUIRE(planned.has_value());
    return planned->file_name();
  };
  using namespace std::chrono;
  CHECK(on(year{7} / 3 / 9) == "noaa_coops-8761724-00070309-00070309.csv");
  CHECK(on(year{9999} / 12 / 31) == "noaa_coops-8761724-99991231-99991231.csv");
  CHECK(on(year{10000} / 1 / 1) == "noaa_coops-8761724.csv");
  CHECK(on(year{-1} / 12 / 31) == "noaa_coops-8761724.csv");
}

TEST_CASE("a catalog station's stem is its provider and id", "[view][export]") {
  const auto stem = []<core::Provider P>(const view::CatalogRef<P>& ref) {
    return view::file_stem(view::ExportStation{ref});
  };
  CHECK(stem(coops_ref("8761724")) == "noaa_coops-8761724");
  CHECK(view::file_stem(gauge("8761724", "Grand Isle")) ==
        "noaa_coops-8761724");
  CHECK(stem(view::CatalogRef<core::provider::Usgs>{
            .id = core::StationId<core::provider::Usgs>::make("USGS-07374000")
                      .value()}) == "usgs-USGS-07374000");
  CHECK(
      stem(view::CatalogRef<core::provider::Ndbc>{
          .id =
              core::StationId<core::provider::Ndbc>::make("41002").value()}) ==
      "ndbc-41002");
}

TEST_CASE("a project station's stem is its name made safe", "[view][export]") {
  struct Named {
    std::string id;
    std::string name;
    std::string expected;
  };
  const std::string crabs = "\xF0\x9F\xA6\x80\xF0\x9F\xA6\x80";  // 2 x 4 bytes
  std::string long_crabs;
  std::string cut_crabs;
  for (int i = 0; i < 20; ++i) {
    long_crabs += crabs;
    cut_crabs += i < 8 ? crabs : "";
  }
  const std::vector<Named> cases{
      {.id = "Shell Beach",
       .name = "Shell Beach",
       .expected = "project-Shell Beach"},
      {.id = "8761724",
       .name = "Grand Isle",
       .expected = "project-Grand Isle-8761724"},
      {.id = "8761724", .name = "", .expected = "project-8761724"},
      {.id = "Shell Beach#2",
       .name = "Shell Beach",
       .expected = "project-Shell Beach-Shell Beach_2-n5"},
      {.id = "../../etc/passwd",
       .name = "../../etc/passwd",
       .expected = "project-etc_passwd-n5"},
      {.id = "C:\\a", .name = "C:\\a", .expected = "project-C_a-n5"},
      {.id = "CON", .name = "CON", .expected = "project-CON"},
      {.id = "nul.txt", .name = "nul.txt", .expected = "project-nul.txt"},
      {.id = "St. Johns R.",
       .name = "St. Johns R.",
       .expected = "project-St. Johns R-n5"},
      {.id = "a\r\n\tb\x7F",
       .name = "a\r\n\tb\x7F",
       .expected = "project-a_b-n5"},
      {.id = "a_/_b", .name = "a_/_b", .expected = "project-a__b-n5"},
      // A right-to-left override would show "gnp.exe" as "exe.png".
      {.id = "x\xE2\x80\xAEgnp",
       .name = "x\xE2\x80\xAEgnp",
       .expected = "project-x_gnp-n5"},
      {.id = "Fort-de-France, \xC3\x89",
       .name = "Fort-de-France, \xC3\x89",
       .expected = "project-Fort-de-France, \xC3\x89"},
      {.id = "///", .name = "...", .expected = "project-n5"},
      {.id = long_crabs,
       .name = long_crabs,
       .expected = "project-" + cut_crabs + "-n5"},
      // Cut before a character that would not fit whole.
      {.id = "x" + long_crabs,
       .name = "x" + long_crabs,
       .expected = "project-x" + cut_crabs.substr(4) + "-n5"},
      // Characters that show as nothing, or as a blank that is not a space.
      {.id = "a\xC2\xA0", .name = "a\xC2\xA0", .expected = "project-a-n5"},
      {.id = "a\xC2\xAD"
             "b",
       .name = "a\xC2\xAD"
               "b",
       .expected = "project-a_b-n5"},
      {.id = "a\xE1\xA0\x8E"
             "b",
       .name = "\xE3\x85\xA4",
       .expected = "project-a_b-n5"},
      {.id = "a\xF3\xA0\x81\x81", .name = "a", .expected = "project-a-a-n5"},
  };
  for (const Named& c : cases) {
    CAPTURE(c.id, c.name);
    CHECK(view::file_stem(project_station(c.id, c.name, 4)) == c.expected);
  }
}

TEST_CASE("two names that clean to one text stay two", "[view][export]") {
  const std::string same(200, 'a');
  CHECK(view::file_stem(project_station("A/B", "A/B", 0)) !=
        view::file_stem(project_station("A:B", "A:B", 1)));
  CHECK(view::file_stem(project_station(same + "1", same + "1", 0)) !=
        view::file_stem(project_station(same + "2", same + "2", 1)));
  // Nor does a number read as another station's id.
  CHECK(view::file_stem(project_station("A/B", "A/B", 0)) !=
        view::file_stem(project_station("1", "A_B", 1)));
  // The last station of the largest layer: its number does not wrap to 0.
  CHECK(view::file_stem(project_station("/", "/", 0xFFFFFFFFU)) ==
        "project-n4294967296");
}

TEST_CASE("a file made of a layer is named after it", "[view][export]") {
  const auto named = [](std::string_view name, std::string_view file) {
    return view::layer_file_name("marks", {.name = name, .file = file}, "csv");
  };
  CHECK(named("ivan_marks.txt", "ivan_marks.txt") == "marks-ivan_marks.csv");
  // Renamed: only its own file's extension is one.
  CHECK(named("Ivan v2.1", "ivan_marks.txt") == "marks-Ivan v2.1.csv");
  CHECK(named("Ivan.txt", "marks") == "marks-Ivan.txt.csv");
  CHECK(named(".hidden", ".hidden") == "marks-hidden.csv");
  CHECK(view::layer_file_name("scatter", {.name = "Ivan", .file = "i.csv"},
                              "png") == "scatter-Ivan.png");
}

TEST_CASE("a layer's name is made safe for a file", "[view][export]") {
  const auto named = [](std::string_view name) {
    return view::layer_file_name("marks", {.name = name, .file = "a.csv"},
                                 "csv");
  };
  // Windows has devices of these names, whatever the extension.
  CHECK(named("CON") == "marks-CON.csv");
  CHECK(named("nul.csv") == "marks-nul.csv");
  CHECK(named("../../etc/passwd") == "marks-etc_passwd.csv");
  CHECK(named("C:\\a?b*c") == "marks-C_a_b_c.csv");
  CHECK(named("a\r\n\tb\x7F") == "marks-a_b.csv");
  // A right-to-left override would show "vsc.exe" as "exe.csv".
  CHECK(named("x\xE2\x80\xAEvsc") == "marks-x_vsc.csv");
  CHECK(named("Fort-de-France, \xC3\x89") ==
        "marks-Fort-de-France, \xC3\x89.csv");
  CHECK(named("a \xFF"
              "b") == "marks-a _b.csv");
  CHECK(named("...") == "marks.csv");
  CHECK(named("") == "marks.csv");
  CHECK(named(std::string(300, 'a')) ==
        "marks-" + std::string(64, 'a') + ".csv");
}
