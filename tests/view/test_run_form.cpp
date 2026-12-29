// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/cf_time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/must.hpp"
#include "mov/view/run_form.hpp"

namespace {

using namespace std::chrono_literals;
using mov::core::Time;
using mov::core::VerticalDatum;
using mov::io::AdcircKind;
using mov::io::FormatErrc;
using mov::test::must;
using mov::view::AsciiRun;
using mov::view::CrsFault;
using mov::view::DatumAnswer;
using mov::view::NetcdfRun;
using mov::view::OptionState;
using mov::view::PlaceAnswer;
using mov::view::RunAnswers;
using mov::view::RunForm;
using mov::view::RunOption;
using mov::view::state_of;

constexpr Time sep5 = std::chrono::sys_days{std::chrono::year{2004} / 9 / 5};

AsciiRun ascii(AdcircKind kind = AdcircKind::elevation) {
  return {.found = {.header = {.snapshots = 337,
                               .stations = 112,
                               .columns = mov::io::column_count(kind)},
                    .steps = {.count = 337, .first = 168h, .last = 336h}},
          .kind = kind};
}

NetcdfRun netcdf(AdcircKind kind, std::optional<Time> start = sep5) {
  NetcdfRun run{.found = {.kind = kind,
                          .stations = 112,
                          .steps = {.count = 337, .first = 168h, .last = 336h},
                          .first = mov::core::Xy{.x = -88.07, .y = 30.25}}};
  run.found.time_units = mov::io::TimeUnitsAttr{
      .text = "seconds since", .parsed = start.transform([](Time epoch) {
        return mov::io::CfTimeUnits{.unit = mov::io::CfTimeUnit::second,
                                    .epoch = epoch};
      })};
  return run;
}

/// `form` with an answer to its question: the stations are there, but for what
/// `change` does to it.
template <class Change>
RunForm looked_at(RunForm form, Change change) {
  PlaceAnswer answer{
      .asked = must(mov::view::question_of(form)),
      .crs = mov::io::CrsInfo{.name = "WGS 84",
                              .kind = mov::io::CrsKind::geographic},
      .stations = 112,
      .first = mov::core::Xy{.x = -88.07, .y = 30.25}};
  change(answer);
  form.places = std::move(answer);
  return form;
}
RunForm looked_at(RunForm form) {
  return looked_at(std::move(form), [](PlaceAnswer&) {});
}

RunForm answered_ascii() {
  RunForm form = run_form(ascii(), mov::view::first_answers());
  std::get<AsciiRun>(form.file).station_file = "stations.txt";
  form.run.datum = DatumAnswer{VerticalDatum::navd88};
  form.run.start = {.date = "Sep 5, 2004", .time = "00:00"};
  return looked_at(std::move(form));
}

std::vector<OptionState> states(const RunForm& form) {
  return {state_of(form, RunOption::station_file),
          state_of(form, RunOption::crs), state_of(form, RunOption::datum),
          state_of(form, RunOption::cold_start)};
}

using enum OptionState;

}  // namespace

TEST_CASE("the kinds that fit a number of columns", "[view][run_form]") {
  using enum AdcircKind;
  CHECK(mov::view::kinds_of(1) ==
        std::vector{elevation, pressure, ice, water_level_correction});
  CHECK(mov::view::kinds_of(2) == std::vector{velocity, wind});
  CHECK(mov::view::kinds_of(3).empty());
}

TEST_CASE("the name of a file says its kind, where it fits",
          "[view][run_form]") {
  using enum AdcircKind;
  using mov::view::likely_kind;
  CHECK(likely_kind("ivan_fort.61", 1) == elevation);
  CHECK(likely_kind("ivan_FORT.71", 1) == pressure);
  CHECK(likely_kind("fort.91", 1) == ice);
  CHECK(likely_kind("fort.62", 2) == velocity);
  CHECK(likely_kind("fort.72", 2) == wind);
  CHECK(likely_kind("dynamicWaterlevelCorrection.61", 1) ==
        water_level_correction);
  // The columns are what the file has, whatever it is called.
  CHECK(likely_kind("fort.72", 1) == elevation);
  CHECK(likely_kind("winds.txt", 2) == velocity);
}

TEST_CASE("an ASCII output asks for all that it does not say",
          "[view][run_form]") {
  const RunForm form = run_form(ascii(), mov::view::first_answers());
  CHECK(states(form) == std::vector{missing, answered, missing, missing});
  CHECK(mov::view::asks(form));
  CHECK_FALSE(mov::view::question_of(form));
  CHECK(states(answered_ascii()) ==
        std::vector{answered, answered, answered, answered});
  // Its options are shown even when all are answered.
  CHECK(mov::view::asks(answered_ascii()));
}

TEST_CASE("the datum is asked of water levels only, and none is an answer",
          "[view][run_form]") {
  CHECK(state_of(run_form(ascii(AdcircKind::pressure), {}), RunOption::datum) ==
        answered);
  RunForm form = answered_ascii();
  form.run.datum.reset();
  CHECK(state_of(form, RunOption::datum) == missing);
  form.run.datum = DatumAnswer{};
  CHECK(state_of(form, RunOption::datum) == answered);
}

TEST_CASE("a coordinate system is a number, and the stations are in it",
          "[view][run_form]") {
  RunForm form = answered_ascii();
  const auto crs = [&form](std::string typed) {
    form.run.crs = std::move(typed);
    return state_of(form, RunOption::crs);
  };
  CHECK(crs(" 4326 ") == answered);
  CHECK(crs("") == missing);
  CHECK(crs("UTM 16") == wrong);
  CHECK(crs("-1") == wrong);
  // Another one is looked at again.
  CHECK(crs("26916") == checking);
  CHECK(state_of(form, RunOption::station_file) == checking);
  form =
      looked_at(form, [](PlaceAnswer& a) { a.fault = CrsFault::not_a_grid; });
  CHECK(state_of(form, RunOption::crs) == wrong);
  CHECK(state_of(form, RunOption::station_file) == answered);
}

TEST_CASE("a station file must be read, and have as many stations",
          "[view][run_form]") {
  const RunForm form = answered_ascii();
  const RunForm other =
      looked_at(form, [](PlaceAnswer& a) { a.stations = 111; });
  CHECK(states(other) == std::vector{wrong, answered, answered, answered});
  const RunForm unread = looked_at(form, [](PlaceAnswer& a) {
    a.stations.reset();
    a.fault = mov::io::Error{mov::io::ParseError::make(
        mov::io::ParseErrc::bad_integer, {.line = 1}, "x")};
  });
  CHECK(states(unread) == std::vector{wrong, answered, answered, answered});
}

TEST_CASE("the start is a date and time, and gives what the data cover",
          "[view][run_form]") {
  RunForm form = answered_ascii();
  CHECK(mov::view::cover_of(form) ==
        mov::view::Cover{.first = sep5 + 168h, .last = sep5 + 336h});
  form.run.start.time = "06:30";
  CHECK(mov::view::start_of(form) == sep5 + 6h + 30min);
  form.run.start.time = "25:00";
  CHECK(state_of(form, RunOption::cold_start) == wrong);
  CHECK_FALSE(mov::view::cover_of(form));
  form.run.start = {.date = "soon", .time = "00:00"};
  CHECK(state_of(form, RunOption::cold_start) == wrong);
}

TEST_CASE("what a netCDF output states is not asked", "[view][run_form]") {
  const RunForm wind =
      looked_at(run_form(netcdf(AdcircKind::wind), mov::view::first_answers()));
  CHECK_FALSE(mov::view::asks(wind));
  CHECK(mov::view::start_of(wind) == sep5);
  // A water level has no datum in the file, and the others may have no date.
  CHECK(mov::view::asks(looked_at(
      run_form(netcdf(AdcircKind::elevation), mov::view::first_answers()))));
  const RunForm undated = looked_at(run_form(
      netcdf(AdcircKind::wind, std::nullopt), mov::view::first_answers()));
  CHECK(mov::view::asks(undated));
  CHECK(state_of(undated, RunOption::cold_start) == missing);
  // Stations that are not certain are looked at by the user.
  CHECK(mov::view::asks(looked_at(wind, [](PlaceAnswer& a) {
    a.doubts = {{.code = mov::io::WarningCode::crs_mismatch}};
  })));
  CHECK(mov::view::asks(looked_at(
      wind, [](PlaceAnswer& a) { a.fault = CrsFault::not_degrees; })));
}

TEST_CASE("a file takes another's answers, but what it states",
          "[view][run_form]") {
  const RunAnswers from = answered_ascii().run;
  const RunForm wind =
      run_form(netcdf(AdcircKind::wind, sep5 + 24h), RunAnswers{.crs = "1"});
  const RunForm shared = with_answers_of(wind, from);
  CHECK(shared.run == from);
  CHECK(mov::view::start_of(shared) == sep5 + 24h);
  const RunForm undated = with_answers_of(
      run_form(netcdf(AdcircKind::wind, std::nullopt), {}), from);
  CHECK(mov::view::start_of(undated) == sep5);
  // By itself a new file gets all but the start.
  CHECK(run_form(ascii(), from).run ==
        RunAnswers{.crs = from.crs,
                   .datum = from.datum,
                   .start = mov::view::first_answers().start});
}

TEST_CASE("a reader's error is of an option, or of the file",
          "[view][run_form]") {
  const auto option = [](FormatErrc code) {
    return mov::view::option_at_fault(
        mov::io::FormatError{.code = code, .subject = {}});
  };
  CHECK(option(FormatErrc::cold_start_required) == RunOption::cold_start);
  CHECK(option(FormatErrc::time_out_of_range) == RunOption::cold_start);
  CHECK(option(FormatErrc::station_count_mismatch) == RunOption::station_file);
  CHECK(option(FormatErrc::bad_coordinates) == RunOption::crs);
  CHECK_FALSE(option(FormatErrc::missing_variable));
  CHECK_FALSE(mov::view::option_at_fault(mov::io::Cancelled{}));
  RunForm form = answered_ascii();
  form.refused = {.option = RunOption::cold_start,
                  .error = mov::io::Cancelled{}};
  CHECK(states(form) == std::vector{answered, answered, answered, wrong});
}
