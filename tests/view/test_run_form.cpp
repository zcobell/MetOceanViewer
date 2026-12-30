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
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/cf_time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/must.hpp"
#include "mov/view/add_form.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/run_sharing.hpp"

namespace {

using namespace std::chrono_literals;
using mov::core::Time;
using mov::core::VerticalDatum;
using mov::io::AdcircKind;
using mov::io::AdcircUnits;
using mov::io::FormatErrc;
using mov::test::must;
using mov::view::Answer;
using mov::view::AnsweredBy;
using mov::view::AnswerState;
using mov::view::AsciiRun;
using mov::view::CrsFault;
using mov::view::DatumAnswer;
using mov::view::NetcdfRun;
using mov::view::PlaceAnswer;
using mov::view::RunAnswers;
using mov::view::RunForm;
using mov::view::RunQuestion;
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

RunForm form_of(mov::view::RunFile file) {
  return {.file = std::move(file), .run = mov::view::first_answers()};
}
template <class T>
Answer<T> by_user(T value) {
  return {.value = std::move(value), .by = AnsweredBy::user};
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
  RunForm form = form_of(ascii());
  std::get<AsciiRun>(form.file).station_file = "stations.txt";
  form.run.crs.by = AnsweredBy::user;
  form.run.datum = by_user(DatumAnswer{VerticalDatum::navd88});
  form.run.start =
      by_user(mov::view::StartEntry{.date = "Sep 5, 2004", .time = "00:00"});
  return looked_at(std::move(form));
}

std::vector<AnswerState> states(const RunForm& form) {
  return {state_of(form, RunQuestion::station_file),
          state_of(form, RunQuestion::crs), state_of(form, RunQuestion::datum),
          state_of(form, RunQuestion::cold_start)};
}

using enum AnswerState;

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
  const RunForm form = form_of(ascii());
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
  CHECK(state_of(form_of(ascii(AdcircKind::pressure)), RunQuestion::datum) ==
        answered);
  RunForm form = answered_ascii();
  form.run.datum.reset();
  CHECK(state_of(form, RunQuestion::datum) == missing);
  form.run.datum = by_user(DatumAnswer{});
  CHECK(state_of(form, RunQuestion::datum) == answered);
}

TEST_CASE("a coordinate system is a number, and the stations are in it",
          "[view][run_form]") {
  RunForm form = answered_ascii();
  const auto crs = [&form](std::string typed) {
    form.run.crs = by_user(std::move(typed));
    return state_of(form, RunQuestion::crs);
  };
  CHECK(crs(" 4326 ") == answered);
  CHECK(crs("") == missing);
  CHECK(crs("UTM 16") == wrong);
  CHECK(crs("-1") == wrong);
  // Another one is looked at again.
  CHECK(crs("26916") == checking);
  CHECK(state_of(form, RunQuestion::station_file) == checking);
  form =
      looked_at(form, [](PlaceAnswer& a) { a.fault = CrsFault::not_a_grid; });
  CHECK(state_of(form, RunQuestion::crs) == wrong);
  CHECK(state_of(form, RunQuestion::station_file) == answered);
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
  form.run.start.value.time = "06:30";
  CHECK(mov::view::start_of(form) == sep5 + 6h + 30min);
  form.run.start.value.time = "25:00";
  CHECK(state_of(form, RunQuestion::cold_start) == wrong);
  CHECK_FALSE(mov::view::cover_of(form));
  form.run.start.value.date = "soon";
  CHECK(state_of(form, RunQuestion::cold_start) == wrong);
}

TEST_CASE("what a netCDF output states is not asked", "[view][run_form]") {
  RunForm wind = looked_at(form_of(netcdf(AdcircKind::wind)));
  wind.run.crs.by = AnsweredBy::file;
  CHECK_FALSE(mov::view::asks(wind));
  CHECK(mov::view::start_of(wind) == sep5);
  // A water level has no datum in the file, and the others may have no date.
  RunForm level = looked_at(form_of(netcdf(AdcircKind::elevation)));
  level.run.crs.by = AnsweredBy::file;
  CHECK(mov::view::asks(level));
  RunForm undated = looked_at(form_of(netcdf(AdcircKind::wind, std::nullopt)));
  undated.run.crs.by = AnsweredBy::file;
  CHECK(mov::view::asks(undated));
  CHECK(state_of(undated, RunQuestion::cold_start) == missing);
  // Stations that are not certain are looked at by the user.
  CHECK(mov::view::asks(looked_at(wind, [](PlaceAnswer& a) {
    a.doubts = {{.code = mov::io::WarningCode::crs_mismatch}};
  })));
  CHECK(
      mov::view::asks(looked_at(wind, [](PlaceAnswer& a) { a.outside = 1; })));
  CHECK(mov::view::asks(looked_at(
      wind, [](PlaceAnswer& a) { a.fault = CrsFault::not_degrees; })));
}

TEST_CASE("an answer that nobody saw in a file keeps it from going unseen",
          "[view][run_form]") {
  using enum AnsweredBy;
  RunForm wind = looked_at(form_of(netcdf(AdcircKind::wind)));
  const auto with = [&wind](AnsweredBy by) {
    wind.run.crs.by = by;
    return std::pair{mov::view::asks(wind), mov::view::may_go_unseen(wind)};
  };
  // What is not from the file is asked, and complete all the same.
  CHECK(with(file) == std::pair{false, true});
  CHECK(with(user) == std::pair{true, true});
  CHECK(with(run) == std::pair{true, true});
  CHECK(with(preset) == std::pair{true, false});
  CHECK(with(remembered) == std::pair{true, false});
  CHECK(state_of(wind, RunQuestion::crs) == answered);
  // Neither does one whose stations are in doubt.
  wind.run.crs.by = file;
  CHECK_FALSE(mov::view::may_go_unseen(
      looked_at(wind, [](PlaceAnswer& a) { a.outside = 1; })));
  // The datum of water levels, too.
  RunForm level = answered_ascii();
  level.run.units = by_user(AdcircUnits::metric);
  CHECK(mov::view::may_go_unseen(level));
  level.run.datum =
      Answer{.value = must(level.run.datum).value, .by = remembered};
  CHECK_FALSE(mov::view::may_go_unseen(level));
}

TEST_CASE("the units of a run are metric in degrees, else asked",
          "[view][run_form]") {
  using mov::view::units_of;
  RunForm form = answered_ascii();
  CHECK(units_of(form) ==
        Answer{.value = AdcircUnits::metric, .by = AnsweredBy::preset});
  CHECK(state_of(form, RunQuestion::units) == answered);
  // A run on a grid can be in feet, and nobody has said it.
  form.run.crs = by_user(std::string{"26916"});
  form = looked_at(std::move(form), [](PlaceAnswer& a) {
    a.crs =
        mov::io::CrsInfo{.name = "UTM", .kind = mov::io::CrsKind::projected};
  });
  CHECK_FALSE(units_of(form));
  CHECK(state_of(form, RunQuestion::units) == missing);
  form.run.units =
      Answer{.value = AdcircUnits::english, .by = AnsweredBy::remembered};
  CHECK(units_of(form) == form.run.units);
  // In degrees again, what another run was in means nothing. What the user says
  // does.
  form.run.crs = by_user(std::string{"4326"});
  CHECK(units_of(form) ==
        Answer{.value = AdcircUnits::metric, .by = AnsweredBy::preset});
  form.run.units->by = AnsweredBy::run;
  CHECK(units_of(form) == form.run.units);
  // Whatever it holds, but for the file that says it.
  CHECK(is_asked(form_of(ascii(AdcircKind::ice)), RunQuestion::units));
  CHECK_FALSE(is_asked(form_of(netcdf(AdcircKind::wind)), RunQuestion::units));
}

TEST_CASE("only what was asked and answered is given to another file",
          "[view][run_form]") {
  const RunForm levels = answered_ascii();
  const RunAnswers given = given_in(levels);
  CHECK(given.crs.value == "4326");
  CHECK(given.datum == levels.run.datum);
  CHECK(given.start == levels.run.start);
  CHECK_FALSE(given.units);  // preset
  CHECK(given_in(form_of(ascii())) == RunAnswers{});
  // A wind has no datum to give, and one that says its start no start.
  RunForm wind = levels;
  wind.file = netcdf(AdcircKind::wind);
  CHECK(given_in(wind) == RunAnswers{.crs = given.crs});
  // Nor is what is no number, or no date, an answer.
  RunForm typing = levels;
  typing.run.crs.value = "UTM";
  CHECK(given_in(typing).crs.value.empty());

  const RunForm taker = with_answers_of(
      form_of(netcdf(AdcircKind::elevation, sep5 + 24h)), given);
  CHECK(taker.run.crs.by == AnsweredBy::run);
  CHECK(must(taker.run.datum) ==
        Answer{.value = DatumAnswer{VerticalDatum::navd88},
               .by = AnsweredBy::run});
  // What the file states stays.
  CHECK(mov::view::start_of(taker) == sep5 + 24h);
  RunForm certain = form_of(netcdf(AdcircKind::wind));
  certain.run.crs.by = AnsweredBy::file;
  CHECK(with_answers_of(certain, given).run.crs == certain.run.crs);
  // And nothing is taken away.
  CHECK(with_answers_of(levels, RunAnswers{}) == levels);
}

TEST_CASE("what was answered for a run is shared, and then proposed",
          "[view][run_sharing]") {
  mov::view::RunSharing sharing;
  CHECK(sharing.on());
  const RunForm levels = answered_ascii();
  const RunForm next = form_of(netcdf(AdcircKind::wind, std::nullopt));
  CHECK(sharing.proposed() == mov::view::first_answers());
  CHECK(sharing.shared_with(next) == next);
  sharing.entered(levels);
  CHECK(sharing.shared_with(next).run.start.value == levels.run.start.value);
  sharing.set_on(false);
  CHECK(sharing.shared_with(next) == next);
  // Each for itself: this one is nobody else's.
  RunForm alone = levels;
  alone.run.datum = by_user(DatumAnswer{VerticalDatum::msl});
  sharing.entered(alone);
  sharing.set_on(true);
  CHECK(must(sharing.shared_with(next).run.datum).value.stated ==
        VerticalDatum::navd88);
  // Added, it is proposed to the next run, all but the start.
  CHECK(sharing.proposed() == mov::view::first_answers());
  sharing.added(levels);
  sharing.closed();
  CHECK(sharing.shared_with(next) == next);
  const RunAnswers proposed = sharing.proposed();
  CHECK(proposed.crs.by == AnsweredBy::remembered);
  CHECK(must(proposed.datum) ==
        Answer{.value = DatumAnswer{VerticalDatum::navd88},
               .by = AnsweredBy::remembered});
  CHECK(proposed.start == mov::view::first_answers().start);
}

TEST_CASE("a file that came with its answers has them for its own",
          "[view][run_form]") {
  const mov::view::RunSeed seed{
      .answers = {.crs = {.value = "26916"},
                  .datum = Answer{.value = DatumAnswer{}},
                  .units = Answer{.value = AdcircUnits::english}},
      .station_file = "stations.txt"};
  const RunForm form = seeded(form_of(ascii()), seed);
  CHECK(form.run.crs ==
        Answer{.value = std::string{"26916"}, .by = AnsweredBy::file});
  CHECK(must(form.run.datum).by == AnsweredBy::file);
  CHECK(units_of(form) ==
        Answer{.value = AdcircUnits::english, .by = AnsweredBy::file});
  CHECK(std::get<AsciiRun>(form.file).station_file == "stations.txt");
  // What it did not say is asked, and what it said is not overwritten.
  CHECK(state_of(form, RunQuestion::cold_start) == missing);
  CHECK(with_answers_of(form, given_in(answered_ascii())).run.crs ==
        form.run.crs);
  // One that came with all of them asks nothing.
  mov::view::RunSeed whole = seed;
  whole.answers.start.value = {.date = "Sep 5, 2004", .time = "00:00"};
  CHECK_FALSE(mov::view::asks(looked_at(seeded(form_of(ascii()), whole))));
  CHECK(mov::view::asks(looked_at(form)));
}

TEST_CASE("only the user knows what an imported shift was for",
          "[view][run_form]") {
  using mov::view::ShiftMeant;
  mov::view::RunSeed seed{.answers = {.crs = {.value = "4326"}}, .shift = -5h};
  // A run that says all of itself, which would else be read unseen.
  const RunForm silent = looked_at(form_of(netcdf(AdcircKind::wind)));
  REQUIRE_FALSE(
      mov::view::asks(looked_at(seeded(silent, {.answers = seed.answers}))));
  RunForm form = looked_at(seeded(silent, seed));
  CHECK(is_asked(form, RunQuestion::time_shift));
  CHECK(state_of(form, RunQuestion::time_shift) == missing);
  CHECK(mov::view::asks(form));
  CHECK_FALSE(mov::view::may_go_unseen(form));
  CHECK_FALSE(plan_of(mov::view::AddForm{form}).has_value());
  CHECK(later_of(form) == 0h);

  const auto later = [&form](ShiftMeant meant) {
    form.shift =
        mov::view::ImportedShift{.by = must(form.shift).by, .meant = meant};
    CHECK(state_of(form, RunQuestion::time_shift) == answered);
    CHECK(mov::view::may_go_unseen(form));
    const auto plan = must(plan_of(mov::view::AddForm{form}));
    return std::get<mov::view::RunPlan>(plan).later;
  };
  const Time first = must(cover_of(form)).first;
  // v4 drew the first value at the start in the computer's time zone, and the
  // shift after that. In Chicago, in summer, -5 h took the zone out again:
  // what is left is the start in UTC.
  constexpr auto chicago = 5h;
  CHECK(first + later(ShiftMeant::time_zone) == first + chicago + *seed.shift);
  // On a computer whose clock is in UTC it moved the run.
  constexpr auto greenwich = 0h;
  CHECK(first + later(ShiftMeant::the_run) == first + greenwich + *seed.shift);

  // Looked into again, it is still answered.
  CHECK(answered_before(seeded(silent, seed), form).shift == form.shift);
}

TEST_CASE("a file looked into again keeps its answers", "[view][run_form]") {
  const RunForm before = answered_ascii();
  RunForm found = form_of(ascii(AdcircKind::pressure));
  std::get<AsciiRun>(found.file).found.header.stations = 113;
  const RunForm again = answered_before(found, before);
  CHECK(again.run == before.run);
  CHECK(kind_of(again) == AdcircKind::elevation);
  CHECK(std::get<AsciiRun>(again.file).station_file == "stations.txt");
  CHECK(station_count_of(again) == 113);
  // Its stations are looked for anew.
  CHECK(state_of(again, RunQuestion::station_file) == checking);
  // Of other columns, it is what those are.
  std::get<AsciiRun>(found.file) = ascii(AdcircKind::velocity);
  CHECK(kind_of(answered_before(found, before)) == AdcircKind::velocity);
}

TEST_CASE("a reader's error is of an answer that is asked, or of the file",
          "[view][run_form]") {
  const auto question = [](const RunForm& form, FormatErrc code) {
    return mov::view::question_at_fault(
        form, mov::io::FormatError{.code = code, .subject = {}});
  };
  const RunForm form = answered_ascii();
  CHECK(question(form, FormatErrc::cold_start_required) ==
        RunQuestion::cold_start);
  CHECK(question(form, FormatErrc::time_out_of_range) ==
        RunQuestion::cold_start);
  CHECK(question(form, FormatErrc::bad_coordinates) == RunQuestion::crs);
  CHECK_FALSE(question(form, FormatErrc::missing_variable));
  CHECK_FALSE(mov::view::question_at_fault(form, mov::io::Cancelled{}));
  // A file that has its own start is not asked for one: this is its fault.
  CHECK_FALSE(question(form_of(netcdf(AdcircKind::wind)),
                       FormatErrc::time_out_of_range));
  // Another count of stations is no answer's fault.
  CHECK_FALSE(question(form, FormatErrc::station_count_mismatch));
  CHECK(mov::view::is_of_station_count(mov::io::FormatError{
      .code = FormatErrc::station_count_mismatch, .subject = {}}));
}

TEST_CASE("a refusal stays until its own question is answered in another way",
          "[view][run_form]") {
  RunForm refused = answered_ascii();
  refused.refused = {.question = RunQuestion::cold_start,
                     .error = mov::io::Cancelled{}};
  CHECK(states(refused) == std::vector{answered, answered, answered, wrong});
  const auto after = [&refused](auto change) {
    RunForm form = refused;
    change(form.run);
    return without_mended(std::move(form), refused).refused.has_value();
  };
  CHECK(after([](RunAnswers& run) { run.datum.reset(); }));
  CHECK(after([](RunAnswers& run) { run.start.by = AnsweredBy::run; }));
  CHECK_FALSE(after([](RunAnswers& run) { run.start.value.time = "06:00"; }));
  // The answers of another file mend it as well.
  RunAnswers given;
  given.start =
      by_user(mov::view::StartEntry{.date = "Sep 6, 2004", .time = "00:00"});
  CHECK_FALSE(with_answers_of(refused, given).refused);
}
