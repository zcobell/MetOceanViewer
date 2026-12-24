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
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/export.hpp"
#include "mov/view/series_display.hpp"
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
          .range = RangeChoice::fetched};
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

std::vector<core::StationTable> tables_of(const view::DataPlan& plan) {
  auto prepared = view::prepare_export(plan);
  REQUIRE(prepared.has_value());
  return std::visit(
      core::Overloaded{
          [](view::CsvTables& csv) { return std::move(csv.tables); },
          [](auto& one) {
            return std::vector<core::StationTable>{std::move(one.table)};
          }},
      *prepared);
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

std::string file_text(const std::filesystem::path& path) {
  std::ifstream in{path, std::ios::binary};
  return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

/// The (station id, datum) pairs of a CSV's rows, once each.
std::set<std::pair<std::string, std::string>> station_datums(
    std::string_view csv) {
  std::set<std::pair<std::string, std::string>> found;
  bool header = true;
  while (not csv.empty()) {
    const std::size_t end = csv.find("\r\n");
    REQUIRE(end != std::string_view::npos);
    const std::string_view row = csv.substr(0, end);
    csv.remove_prefix(end + 2);
    if (not std::exchange(header, false)) {
      found.emplace(row.substr(0, row.find(',')),
                    row.substr(row.rfind(',') + 1));
    }
  }
  return found;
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
    CHECK(planned->skipped().empty());
  }
}

TEST_CASE("all of a station's series include the hidden ones",
          "[view][export]") {
  const auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  const auto planned =
      view::plan_export(view::DataExport{.format = DataFormat::csv,
                                         .series = SeriesChoice::all,
                                         .range = RangeChoice::fetched},
                        chart);
  const auto tables = tables_of(data_of(planned));
  REQUIRE(tables.size() == 1);
  CHECK(tables.front().schema().size() == 3);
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
  for (const view::PlannedTable& table : data_of(planned).tables()) {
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
      view::Measure::residual);
  const auto shown = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(data_of(shown).tables().size() == 1);
  const auto& only = data_of(shown).tables().front().front();
  CHECK(only.series.front()->role() == view::SeriesRole::residual);
  // The buoy sits out; the hidden gauge was the user's choice.
  REQUIRE(shown->skipped().size() == 1);
  CHECK(shown->skipped().front() ==
        view::SkippedMember{.slot = slot(1),
                            .station = file_station("wave", "Buoy"),
                            .why = view::SitsOut{view::NoPredictions{}}});

  const auto all =
      view::plan_export(view::DataExport{.format = DataFormat::csv,
                                         .series = SeriesChoice::all,
                                         .range = RangeChoice::fetched},
                        chart);
  CHECK(data_of(all).tables().size() == 4);  // two gauges' three, and waves
  CHECK(all->skipped().empty());
}

// ---- Members left out ----

TEST_CASE("members without series are left out, with the reason",
          "[view][export]") {
  auto chart = compare_chart(
      {view::CompareMember{.station = gauge("8761724", "Grand Isle"),
                           .state = view::NotReady::loading},
       member(gauge("8729840", "Pensacola"), level_on(VerticalDatum::mllw)),
       member(project_station("quiet", "Quiet"),
              {hourly(observed_at(VerticalDatum::mllw), {})})});
  // A gap in the slots: C left, F came.
  chart.members.at(5) =
      view::CompareMember{.station = gauge("8771450", "Galveston"),
                          .state = view::NotReady::failed};
  const std::vector<view::SkippedMember> expected{
      {.slot = slot(0),
       .station = file_station("8761724", "Grand Isle"),
       .why = view::NotReady::loading},
      {.slot = slot(2),
       .station = file_station("quiet", "Quiet"),
       .why = view::NoSamples{}},
      {.slot = slot(5),
       .station = file_station("8771450", "Galveston"),
       .why = view::NotReady::failed}};
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  REQUIRE(planned.has_value());
  CHECK(std::ranges::equal(planned->skipped(), expected));

  // Without the one that is ready, the same reasons say why there is nothing.
  chart.members.at(1) = std::nullopt;
  const auto nothing = problem_of<view::NothingToExport>(
      view::plan_export(shown_as(DataFormat::csv), chart));
  CHECK(nothing.skipped == expected);
}

TEST_CASE("nothing shown is nothing to export", "[view][export]") {
  auto chart =
      station_chart(gauge("8761724", "Grand Isle"), display_of(tide_gauge()));
  for (view::ChartedSeries& s : chart.series) {
    s.shown = false;
  }
  problem_of<view::NothingToExport>(
      view::plan_export(shown_as(DataFormat::csv), chart));
  problem_of<view::NothingToExport>(
      view::plan_export(view::ImageExport{ImageFormat::png}, chart));
  problem_of<view::NothingToExport>(
      view::plan_export(shown_as(DataFormat::csv), compare_chart({})));
}

TEST_CASE("an all-Missing series is written, an empty one is not",
          "[view][export]") {
  const auto chart_of = [](const Values& values) {
    return station_chart(
        gauge("8761724", "Grand Isle"),
        display_of({hourly(observed_at(VerticalDatum::mllw), values)}));
  };
  for (const DataFormat format :
       {DataFormat::csv, DataFormat::imeds, DataFormat::station_netcdf}) {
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
          view::ImedsOneQuantity{.first = Quantity::water_level,
                                 .other = Quantity::wave_height});
  }
  SECTION("two datums") {
    const auto chart = compare_chart(
        {member(a, on_mllw), member(b, level_on(VerticalDatum::navd88))});
    const io::DatumConflict conflict{.station = key("8729840"),
                                     .quantity = Quantity::water_level,
                                     .found = VerticalDatum::navd88,
                                     .first_station = key("8761724"),
                                     .expected = VerticalDatum::mllw};
    CHECK(problem_of<view::ImedsMixedDatums>(
              view::plan_export(shown_as(DataFormat::imeds), chart)) ==
          view::ImedsMixedDatums{conflict});
    CHECK(problem_of<view::NetcdfMixedDatums>(
              view::plan_export(shown_as(DataFormat::station_netcdf), chart)) ==
          view::NetcdfMixedDatums{conflict});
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
    CHECK(problem_of<view::ImedsUnitConflict>(
              view::plan_export(shown_as(DataFormat::imeds), chart)) ==
          view::ImedsUnitConflict{conflict});
    CHECK(problem_of<view::NetcdfUnitConflict>(
              view::plan_export(shown_as(DataFormat::station_netcdf), chart)) ==
          view::NetcdfUnitConflict{conflict});
  }
  SECTION("two quantities of one token") {
    const auto chart = compare_chart(
        {member(a, {hourly({.quantity = generic("depth", "a")}, {1.0})}),
         member(b, {hourly({.quantity = generic("depth", "b")}, {1.0})})});
    CHECK(problem_of<view::NetcdfQuantityConflict>(
              view::plan_export(shown_as(DataFormat::station_netcdf), chart)) ==
          view::NetcdfQuantityConflict{{.station = key("8729840"),
                                        .token = "depth",
                                        .first_station = key("8761724")}});
    CHECK(view::plan_export(shown_as(DataFormat::csv), chart).has_value());
  }
}

namespace {

/// The members of the sets below: each breaks another rule with some other.
std::vector<view::CompareMember> member_pool() {
  Kind unitless = observed_at(VerticalDatum::mllw);
  unitless.unit = std::nullopt;
  const auto x = project_station("x", "X");
  const auto y = project_station("y", "Y", 1);
  const auto z = project_station("z", "Z", 2);
  const auto depth = [](std::string_view name) {
    return hourly({.quantity = generic("depth", name)}, {1.0});
  };
  const auto level = hourly(observed_at(VerticalDatum::mllw), {1.0});
  return {member(x, {level}),
          member(y, {level}),
          member(z, {hourly(observed_at(VerticalDatum::msl), {1.0})}),
          member(x, {hourly(observed_at(VerticalDatum::msl), {1.0})}),
          member(z, {hourly(unitless, {1.0})}),
          member(y, {hourly(wave_height, {1.0})}),
          member(z, {depth("a")}),
          member(y, {depth("b")}),
          member(x, {depth("a"), depth("a")}),
          member(y, tide_gauge()),
          member(z, {hourly(observed_at(VerticalDatum::mllw), {})})};
}

/// The stations and columns the request chooses, straight from the members.
std::vector<io::StationColumns> chosen_columns(
    const std::vector<view::CompareMember>& members, SeriesChoice choice) {
  std::vector<io::StationColumns> stations;
  for (const view::CompareMember& m : members) {
    const auto& display = *std::get<view::ReadyMember>(m.state).display;
    std::vector<core::TimeSeries> columns;
    if (choice == SeriesChoice::shown) {
      columns.push_back(display.series.front().series());
    } else {
      for (const view::ShownSeries& s : display.series) {
        columns.push_back(s.series());
      }
    }
    if (std::ranges::any_of(columns,
                            [](const auto& s) { return s.size() > 0; })) {
      stations.push_back(
          {.station = m.station.file, .columns = std::move(columns)});
    }
  }
  return stations;
}

/// Whether a CSV tells every series' rows apart: no two of one station id,
/// token, unit and datum, and no token twice at a member.
bool csv_can_hold(const std::vector<io::StationColumns>& stations) {
  std::set<std::tuple<std::string, std::string, std::string, std::string>> rows;
  for (const io::StationColumns& s : stations) {
    std::set<std::string> tokens;
    for (const core::TimeSeries& c : s.columns) {
      const core::SeriesMeta& meta = c.meta();
      const std::string token{core::token(meta.quantity())};
      if (not tokens.insert(token).second or
          not rows.emplace(std::string{s.station.id.view()}, token,
                           meta.unit() ? core::symbol(*meta.unit()) : "",
                           meta.datum() ? core::to_string(*meta.datum()) : "")
                  .second) {
        return false;
      }
    }
  }
  return true;
}

/// Whether one table can hold the stations, and for IMEDS only one column
/// with one series a station: asked of io::assemble itself.
bool can_hold(DataFormat format,
              const std::vector<io::StationColumns>& stations) {
  if (format == DataFormat::csv) {
    return csv_can_hold(stations);
  }
  const auto table = io::assemble(stations);
  return table.has_value() and
         (format != DataFormat::imeds or table->table.schema().size() == 1);
}

/// `check` for every set of one to three members of the pool.
template <class Check>
void for_each_set(Check check) {
  const auto pool = member_pool();
  const std::size_t n = pool.size();
  for (std::size_t i = 0; i < n * (n + 1) * (n + 1); ++i) {
    std::vector<view::CompareMember> members{pool[i % n]};
    for (const std::size_t j : {(i / n) % (n + 1), i / (n * (n + 1))}) {
      if (j < n) {
        members.push_back(pool[j]);
      }
    }
    check(members);
  }
}

}  // namespace

TEST_CASE("a format is refused exactly when its file cannot hold the set",
          "[view][export]") {
  std::size_t plans = 0;
  std::size_t refusals = 0;
  std::size_t wrong = 0;
  for_each_set([&](const std::vector<view::CompareMember>& members) {
    const auto chart = compare_chart(members);
    for (const SeriesChoice choice : {SeriesChoice::shown, SeriesChoice::all}) {
      const auto stations = chosen_columns(members, choice);
      for (const DataFormat format :
           {DataFormat::csv, DataFormat::imeds, DataFormat::station_netcdf}) {
        const auto planned =
            view::plan_export(view::DataExport{.format = format,
                                               .series = choice,
                                               .range = RangeChoice::fetched},
                              chart);
        const bool holds = not stations.empty() and can_hold(format, stations);
        ++(planned ? plans : refusals);
        wrong += planned.has_value() == holds ? 0U : 1U;
        if (planned) {
          // A plan prepares: nothing is left for assemble to refuse.
          const auto& data = std::get<view::DataPlan>(planned->task());
          const auto prepared = view::prepare_export(data);
          wrong += prepared.has_value() ? 0U : 1U;
          wrong +=
              format == DataFormat::csv or data.tables().size() == 1 ? 0U : 1U;
        }
      }
    }
  });
  CHECK(wrong == 0);
  CHECK(plans > 500);
  CHECK(refusals > 500);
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
                                              .range = RangeChoice::fetched},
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
  problem_of<view::ImedsMixedDatums>(
      all(DataFormat::imeds, {member(a, {mllw}), member(b, {unitless})}));
  problem_of<view::NetcdfQuantityConflict>(all(
      DataFormat::station_netcdf,
      {member(a, {depth_a, mllw}), member(b, {msl, hourly(depth_b, {1.0})})}));
  problem_of<view::NetcdfMixedDatums>(all(
      DataFormat::station_netcdf, {member(a, {mllw}), member(b, {unitless})}));
}

// ---- What the files say ----

TEST_CASE("a compare CSV keeps every member's own datum", "[view][export]") {
  const auto chart = compare_chart(
      {member(gauge("8761724", "Grand Isle"), level_on(VerticalDatum::mllw)),
       member(project_station("river", "River"),
              level_on(VerticalDatum::navd88)),
       member(gauge("8729840", "Pensacola"), level_on(VerticalDatum::mllw)),
       member(project_station("gage", "Gage"), level_on(VerticalDatum::stnd)),
       member(project_station("buoy", "Buoy"), {hourly(wave_height, {1.0})})});
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  const mov::test::ScratchDir dir;
  REQUIRE(planned.has_value());
  const auto path = dir / planned->file_name();
  REQUIRE(io::write_csv(path, tables_of(data_of(planned))).has_value());
  CHECK(station_datums(file_text(path)) ==
        std::set<std::pair<std::string, std::string>>{{"8729840", "MLLW"},
                                                      {"8761724", "MLLW"},
                                                      {"buoy", ""},
                                                      {"gage", "STND"},
                                                      {"river", "NAVD88"}});
}

TEST_CASE("a compare set on one datum reads back from one table",
          "[view][export]") {
  Kind stage = observed_at(VerticalDatum::mllw);
  stage.quantity = generic("stage");
  const auto chart =
      compare_chart({member(gauge("8761724", "Grand Isle"),
                            {hourly(stage, {1.0, std::nullopt, 3.0})}),
                     member(gauge("8729840", "Pensacola"),
                            {hourly(stage, {4.0}, t0 + 30min)})});
  const mov::test::ScratchDir dir;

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
    CHECK(read->value.table.times(core::StationIndex{1}).front() == t0 + 30min);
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
    CHECK(read->value.table.times(core::StationIndex{0}).size() == 2);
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
  const auto chart = compare_chart(
      {{.station = project_station("a", "A"),
        .state = view::ReadyMember{.display = speed_in(
                                       core::SpeedUnit::meter_per_second, 1.0),
                                   .shown = true}},
       {.station = project_station("b", "B", 1),
        .state = view::ReadyMember{
            .display = speed_in(core::SpeedUnit::kilometer_per_hour, 3.6),
            .shown = true}}});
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
  CHECK(data_of(view::plan_export(shown_as(DataFormat::csv), chart))
            .tables()
            .size() == 2);
}

TEST_CASE("a time no file can hold is the one thing left to refuse",
          "[view][export]") {
  const core::Time far{std::chrono::milliseconds{core::max_abs_time_ms} + 1ms};
  const auto chart = station_chart(
      gauge("8761724", "Grand Isle"),
      display_of({hourly(observed_at(VerticalDatum::mllw), {1.0}, far)}));
  const auto planned = view::plan_export(shown_as(DataFormat::csv), chart);
  const auto prepared = view::prepare_export(data_of(planned));
  REQUIRE_FALSE(prepared.has_value());
  CHECK(std::holds_alternative<core::TableError>(prepared.error()));
  // Its day has no eight digits, so the name has none.
  CHECK(planned->file_name() == "noaa_coops-8761724.csv");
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
  chart.window = std::nullopt;
  CHECK(name(view::ImageExport{ImageFormat::pdf}, chart) ==
        "noaa_coops-8761724.pdf");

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
  const auto stem = [](const view::StationRef& ref) {
    return view::file_stem({.ref = ref, .file = file_station("x", "ignored")});
  };
  CHECK(stem(gauge("8761724", "").ref) == "noaa_coops-8761724");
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
       .expected = "project-Shell Beach-Shell Beach_2-5"},
      {.id = "../../etc/passwd",
       .name = "../../etc/passwd",
       .expected = "project-etc_passwd-5"},
      {.id = "C:\\a", .name = "C:\\a", .expected = "project-C_a-5"},
      {.id = "CON", .name = "CON", .expected = "project-CON"},
      {.id = "nul.txt", .name = "nul.txt", .expected = "project-nul.txt"},
      {.id = "St. Johns R.",
       .name = "St. Johns R.",
       .expected = "project-St. Johns R-5"},
      {.id = "a\r\n\tb\x7F",
       .name = "a\r\n\tb\x7F",
       .expected = "project-a_b-5"},
      {.id = "a_/_b", .name = "a_/_b", .expected = "project-a__b-5"},
      // A right-to-left override would show "gnp.exe" as "exe.png".
      {.id = "x\xE2\x80\xAEgnp",
       .name = "x\xE2\x80\xAEgnp",
       .expected = "project-x_gnp-5"},
      {.id = "Fort-de-France, \xC3\x89",
       .name = "Fort-de-France, \xC3\x89",
       .expected = "project-Fort-de-France, \xC3\x89"},
      {.id = "///", .name = "...", .expected = "project-5"},
      {.id = long_crabs,
       .name = long_crabs,
       .expected = "project-" + cut_crabs + "-5"},
      // Cut before a character that would not fit whole.
      {.id = "x" + long_crabs,
       .name = "x" + long_crabs,
       .expected = "project-x" + cut_crabs.substr(4) + "-5"},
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
  // The last station of the largest layer: its number does not wrap to 0.
  CHECK(view::file_stem(project_station("/", "/", 0xFFFFFFFFU)) ==
        "project-4294967296");
}
