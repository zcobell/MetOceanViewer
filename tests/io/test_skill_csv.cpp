// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The CSV of runs against their gauges (mov/io/skill_csv.hpp), read back
// against core's measures.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/test/must.hpp"

namespace core = mov::core;
namespace io = mov::io;
using mov::test::must;
using namespace std::chrono_literals;

namespace {

const core::Time t0{std::chrono::sys_days{std::chrono::year{2004} / 9 / 16}};
const core::TimeRange two_days = must(core::TimeRange::make(t0, t0 + 48h));

/// 48 hourly values on NAVD88: a tide of `height`, `late` hours behind.
[[nodiscard]] core::TimeSeries tide(double height, double late) {
  const auto hours = std::views::iota(0, 48);
  return must(
      must(core::TimeSeries::make(
               core::to_vector(hours | std::views::transform([](int hour) {
                                 return t0 + std::chrono::hours{hour};
                               })),
               core::to_vector(hours | std::views::transform([&](int hour) {
                                 return core::finite_or_missing(
                                     height *
                                     std::sin((hour - late) * std::numbers::pi /
                                              12.0));
                               })),
               core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                       .unit = core::LengthUnit::foot})))
          .assume_datum(core::VerticalDatum::navd88));
}

[[nodiscard]] io::SkillRow row_of(double height, double late) {
  const core::ObsVsModel pair =
      core::ObsVsModel::make(
          {.observed = tide(1.0, 0.0), .modeled = tide(height, late)},
          core::LengthUnit::foot)
          .value();
  const core::Matched matched = core::matched(pair, two_days).value();
  return {
      .run = {.source = "Fine mesh, v2", .id = "8729840", .name = ""},
      .run_changes = "raised 0.12 m",
      .gauge = {.source = "NOAA CO-OPS", .id = "8729840", .name = "Pensacola"},
      .gauge_changes = "unit m stated",
      .compared_with = "observed",
      .distance = core::Length::in(43.25, core::LengthUnit::meter),
      .quantity = core::Quantity::water_level,
      .datum = core::VerticalDatum::navd88,
      .asked = two_days,
      .at_common_times = false,
      .measures = io::SkillMeasures{.matched_times = matched.values().size(),
                                    .first = matched.values().front().time,
                                    .last = matched.values().back().time,
                                    .skill = core::skill(matched).value(),
                                    .peak = core::peaks(pair, two_days),
                                    .peak_remark = ""}};
}

[[nodiscard]] std::string text_of(const std::vector<io::SkillRow>& rows) {
  std::ostringstream out;
  REQUIRE(io::write_skill_csv(out, rows).has_value());
  return std::move(out).str();
}

/// The cells of a line; a quoted one keeps its quotes.
[[nodiscard]] std::vector<std::string> cells_of(std::string_view line) {
  std::vector<std::string> cells(1);
  bool quoted = false;
  std::ranges::for_each(line, [&](char c) {
    quoted = quoted != (c == '"');
    if (c == ',' and not quoted) {
      cells.emplace_back();
    } else {
      cells.back() += c;
    }
  });
  return cells;
}

/// Row `index` by the names of its columns.
[[nodiscard]] std::map<std::string, std::string> cells_by_name(
    const std::string& text, std::ptrdiff_t index = 0) {
  const auto lines =
      core::to_vector(text | std::views::split(std::string_view{"\r\n"}) |
                      std::views::transform([](auto&& line) {
                        return std::string(line.begin(), line.end());
                      }));
  REQUIRE(std::ssize(lines) > index + 2);
  const auto names = cells_of(lines.front());
  const auto cells = cells_of(lines[static_cast<std::size_t>(index + 1)]);
  REQUIRE(names.size() == cells.size());
  std::map<std::string, std::string> out;
  std::ranges::transform(names, cells, std::inserter(out, out.end()),
                         [](const std::string& name, const std::string& cell) {
                           return std::pair{name, cell};
                         });
  REQUIRE(out.size() == names.size());
  return out;
}

[[nodiscard]] double number(const std::string& cell) { return std::stod(cell); }

}  // namespace

TEST_CASE("a run's row says what its numbers are of", "[io][skill_csv]") {
  const auto cells = cells_by_name(text_of({row_of(0.9, 1.0)}));
  CHECK(cells.at("run") == "\"Fine mesh, v2\"");
  CHECK(cells.at("run_station_id") == "8729840");
  CHECK(cells.at("run_station_name").empty());
  CHECK(cells.at("run_changes") == "raised 0.12 m");
  CHECK(cells.at("gauge_source") == "NOAA CO-OPS");
  CHECK(cells.at("gauge_id") == "8729840");
  CHECK(cells.at("gauge_name") == "Pensacola");
  CHECK(cells.at("gauge_changes") == "unit m stated");
  CHECK(cells.at("compared_with") == "observed");
  CHECK(cells.at("distance_m") == "43.25");
  CHECK(cells.at("quantity") == "water_level");
  CHECK(cells.at("unit") == "ft");
  CHECK(cells.at("datum") == "NAVD88");
  CHECK(cells.at("asked_from_utc") == "2004-09-16T00:00:00.000Z");
  CHECK(cells.at("asked_to_utc") == "2004-09-18T00:00:00.000Z");
  CHECK(cells.at("times_used") == "its own");
  CHECK(cells.at("first_time_utc") == "2004-09-16T00:00:00.000Z");
  CHECK(cells.at("last_time_utc") == "2004-09-17T23:00:00.000Z");
  CHECK(cells.at("remark").empty());
}

TEST_CASE("the numbers are core's to the last digit", "[io][skill_csv]") {
  const io::SkillRow row = row_of(0.9, 1.0);
  const io::SkillMeasures& measures = row.measures.value();
  const core::Skill& skill = measures.skill;
  const auto cells = cells_by_name(text_of({row}));
  CHECK(cells.at("matched_times") == "48");
  CHECK(number(cells.at("bias")) == skill.bias);
  CHECK(number(cells.at("rmse")) == skill.rmse);
  CHECK(number(cells.at("r_squared")) == must(skill.r_squared));
  CHECK(number(cells.at("willmott_index")) == must(skill.willmott));
  CHECK(number(cells.at("nash_sutcliffe")) == must(skill.nash_sutcliffe));
  // None for a level.
  CHECK(cells.at("scatter_index").empty());

  const auto& peak = std::get<core::PeakDifference>(measures.peak);
  CHECK(number(cells.at("peak_observed")) == peak.observed.value);
  CHECK(number(cells.at("peak_modeled")) == peak.modeled.value);
  CHECK(number(cells.at("peak_height_difference")) == peak.height());
  CHECK(cells.at("peak_observed_first_utc") == "2004-09-16T06:00:00.000Z");
  CHECK(cells.at("peak_observed_last_utc") == "2004-09-16T06:00:00.000Z");
  CHECK(cells.at("peak_modeled_first_utc") == "2004-09-16T07:00:00.000Z");
  CHECK(cells.at("peak_modeled_last_utc") == "2004-09-16T07:00:00.000Z");
  CHECK(cells.at("peak_delay_minutes") == "60");
  CHECK(cells.at("peak_time_step_minutes") == "60");
  CHECK(cells.at("peak_modeled_beyond_reach").empty());
  CHECK(cells.at("peak_modeled_beyond_reach_utc").empty());
}

TEST_CASE("peaks that are held, and a higher one elsewhere",
          "[io][skill_csv]") {
  io::SkillRow row = row_of(0.9, 1.0);
  // The model is early, by more at the start of the peak than at its end.
  row.measures->peak = core::PeakDifference{
      .unit = core::LengthUnit::foot,
      .observed = {.value = 2.5, .first = t0 + 6h, .last = t0 + 6h + 30min},
      .modeled = {.value = 2.25, .first = t0 + 4h, .last = t0 + 5h + 15min},
      .step = 75min,
      .beyond_reach = core::Extreme{.value = 3.125, .time = t0 + 30h + 12min}};
  row.measures->peak_remark = "Higher elsewhere.";
  const auto cells = cells_by_name(text_of({row}));
  CHECK(cells.at("peak_observed_first_utc") == "2004-09-16T06:00:00.000Z");
  CHECK(cells.at("peak_observed_last_utc") == "2004-09-16T06:30:00.000Z");
  CHECK(cells.at("peak_modeled_first_utc") == "2004-09-16T04:00:00.000Z");
  CHECK(cells.at("peak_modeled_last_utc") == "2004-09-16T05:15:00.000Z");
  CHECK(cells.at("peak_height_difference") == "-0.25");
  // Between the middles, and not rounded to the step.
  CHECK(cells.at("peak_delay_minutes") == "-97.5");
  CHECK(cells.at("peak_time_step_minutes") == "75");
  CHECK(cells.at("peak_modeled_beyond_reach") == "3.125");
  CHECK(cells.at("peak_modeled_beyond_reach_utc") ==
        "2004-09-17T06:12:00.000Z");
  CHECK(cells.at("remark") == "Higher elsewhere.");
}

TEST_CASE("what there is not is empty, with the reason", "[io][skill_csv]") {
  io::SkillRow no_peak = row_of(0.9, 1.0);
  no_peak.measures->peak = core::PeakWithheld{core::NotObserved{}};
  no_peak.measures->peak_remark = "not observed";
  no_peak.at_common_times = true;
  io::SkillRow nothing = row_of(0.9, 1.0);
  nothing.datum.reset();
  nothing.measures = std::unexpected{"=The datums differ."};
  const std::string text = text_of({no_peak, nothing});

  const auto first = cells_by_name(text, 0);
  CHECK(first.at("peak_observed").empty());
  CHECK(first.at("peak_delay_minutes").empty());
  CHECK(first.at("remark") == "not observed");
  CHECK(first.at("times_used") == "common to all runs");
  // Of the peaks even then.
  CHECK(first.at("peak_times_used") == "its own");
  CHECK_FALSE(first.at("bias").empty());

  const auto second = cells_by_name(text, 1);
  CHECK(second.at("datum").empty());
  CHECK(std::ranges::all_of(
      std::array{"unit", "first_time_utc", "matched_times", "bias", "rmse",
                 "r_squared", "peak_times_used", "peak_observed",
                 "peak_time_step_minutes"},
      [&](const char* name) { return second.at(name).empty(); }));
  // A text, so no spreadsheet runs it.
  CHECK(second.at("remark") == "'=The datums differ.");
}

TEST_CASE("a stop ends the statistics between two pieces", "[io][skill_csv]") {
  const std::vector<io::SkillRow> rows(600, row_of(0.9, 1.0));
  std::ostringstream out;
  int polls = 0;
  const auto stopped = io::write_skill_csv(
      out, rows, core::StopToken{[&polls] { return ++polls == 3; }});
  REQUIRE(not stopped.has_value());
  CHECK(std::holds_alternative<io::Cancelled>(stopped.error()));
  CHECK(polls == 3);
  CHECK(text_of({}).ends_with("remark\r\n"));
  CHECK(std::ranges::count(text_of(rows), '\n') == 601);
}
