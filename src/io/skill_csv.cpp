// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/skill_csv.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <format>
#include <iterator>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/csv_cell.hpp"
#include "mov/io/detail/csv_rows.hpp"
#include "mov/io/error.hpp"

namespace mov::io {

namespace {

constexpr std::size_t rows_at_once = 256;
constexpr std::string_view its_own_times = "its own";

/// A column's name, and how it appends a row's cell: nothing for an empty one.
struct Column {
  std::string_view name;
  void (*append)(std::string& out, const SkillRow& row);
};

void append_number(std::string& out, double value) {
  std::format_to(std::back_inserter(out), "{}", value);
}

void append_minutes(std::string& out, std::chrono::milliseconds time) {
  append_number(
      out, std::chrono::duration<double, std::chrono::minutes::period>{time}
               .count());
}

/// A cell of a run that was measured.
template <auto Append>
void of_measures(std::string& out, const SkillRow& row) {
  if (row.measures) {
    Append(out, *row.measures);
  }
}

/// A measure that the data can have none of.
template <std::optional<double> core::Skill::* Measure>
void ratio(std::string& out, const SkillMeasures& of) {
  if (const std::optional<double> value = of.skill.*Measure) {
    append_number(out, *value);
  }
}

/// A cell of a peak that is not withheld.
template <auto Append>
void of_peak(std::string& out, const SkillRow& row) {
  if (not row.measures) {
    return;
  }
  if (const auto* const peak =
          std::get_if<core::PeakDifference>(&row.measures->peak)) {
    Append(out, *peak);
  }
}

using Row = SkillRow;
using Measures = SkillMeasures;
using Peak = core::PeakDifference;
using Out = std::string;

constexpr auto columns = std::to_array<Column>({
    {.name = "run",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.run.source); }},
    {.name = "run_station_id",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.run.id); }},
    {.name = "run_station_name",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.run.name); }},
    {.name = "run_changes",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.run_changes); }},
    {.name = "gauge_source",
     .append = [](Out& o,
                  const Row& r) { append_csv_text(o, r.gauge.source); }},
    {.name = "gauge_id",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.gauge.id); }},
    {.name = "gauge_name",
     .append = [](Out& o, const Row& r) { append_csv_text(o, r.gauge.name); }},
    {.name = "gauge_changes",
     .append = [](Out& o,
                  const Row& r) { append_csv_text(o, r.gauge_changes); }},
    {.name = "compared_with",
     .append = [](Out& o,
                  const Row& r) { append_csv_text(o, r.compared_with); }},
    {.name = "distance_m",
     .append =
         [](Out& o, const Row& r) {
           append_number(o, r.distance.as(core::LengthUnit::meter));
         }},
    {.name = "quantity",
     .append =
         [](Out& o, const Row& r) {
           append_csv_text(o, core::token(r.quantity));
         }},
    {.name = "unit", .append = of_measures<[](Out& o, const Measures& m) {
                       append_csv_text(o, core::symbol(m.skill.unit));
                     }>},
    {.name = "datum",
     .append =
         [](Out& o, const Row& r) {
           if (r.datum) {
             o += core::to_string(*r.datum);
           }
         }},
    {.name = "asked_from_utc",
     .append = [](Out& o,
                  const Row& r) { append_csv_time(o, r.asked.begin()); }},
    {.name = "asked_to_utc",
     .append = [](Out& o, const Row& r) { append_csv_time(o, r.asked.end()); }},
    {.name = "times_used",
     .append =
         [](Out& o, const Row& r) {
           o += r.at_common_times ? "common to all runs" : its_own_times;
         }},
    {.name = "first_time_utc",
     .append = of_measures<[](Out& o, const Measures& m) {
       append_csv_time(o, m.first);
     }>},
    {.name = "last_time_utc",
     .append = of_measures<[](Out& o, const Measures& m) {
       append_csv_time(o, m.last);
     }>},
    {.name = "matched_times",
     .append = of_measures<[](Out& o, const Measures& m) {
       std::format_to(std::back_inserter(o), "{}", m.matched_times);
     }>},
    {.name = "bias", .append = of_measures<[](Out& o, const Measures& m) {
                       append_number(o, m.skill.bias);
                     }>},
    {.name = "rmse", .append = of_measures<[](Out& o, const Measures& m) {
                       append_number(o, m.skill.rmse);
                     }>},
    {.name = "r_squared",
     .append = of_measures<ratio<&core::Skill::r_squared>>},
    {.name = "willmott_index",
     .append = of_measures<ratio<&core::Skill::willmott>>},
    {.name = "nash_sutcliffe",
     .append = of_measures<ratio<&core::Skill::nash_sutcliffe>>},
    {.name = "scatter_index",
     .append = of_measures<ratio<&core::Skill::scatter_index>>},
    {.name = "peak_times_used",
     .append =
         of_measures<[](Out& o, const Measures&) { o += its_own_times; }>},
    {.name = "peak_observed", .append = of_peak<[](Out& o, const Peak& p) {
                                append_number(o, p.observed.value);
                              }>},
    {.name = "peak_observed_first_utc",
     .append = of_peak<[](Out& o, const Peak& p) {
       append_csv_time(o, p.observed.first);
     }>},
    {.name = "peak_observed_last_utc",
     .append = of_peak<[](Out& o, const Peak& p) {
       append_csv_time(o, p.observed.last);
     }>},
    {.name = "peak_modeled", .append = of_peak<[](Out& o, const Peak& p) {
                               append_number(o, p.modeled.value);
                             }>},
    {.name = "peak_modeled_first_utc",
     .append = of_peak<[](Out& o, const Peak& p) {
       append_csv_time(o, p.modeled.first);
     }>},
    {.name = "peak_modeled_last_utc",
     .append = of_peak<[](Out& o, const Peak& p) {
       append_csv_time(o, p.modeled.last);
     }>},
    {.name = "peak_modeled_beyond_reach",
     .append = of_peak<[](Out& o, const Peak& p) {
       if (p.beyond_reach) {
         append_number(o, p.beyond_reach->value);
       }
     }>},
    {.name = "peak_modeled_beyond_reach_utc",
     .append = of_peak<[](Out& o, const Peak& p) {
       if (p.beyond_reach) {
         append_csv_time(o, p.beyond_reach->time);
       }
     }>},
    {.name = "peak_height_difference",
     .append =
         of_peak<[](Out& o, const Peak& p) { append_number(o, p.height()); }>},
    {.name = "peak_delay_minutes",
     .append =
         of_peak<[](Out& o, const Peak& p) { append_minutes(o, p.delay()); }>},
    {.name = "peak_time_step_minutes",
     .append =
         of_peak<[](Out& o, const Peak& p) { append_minutes(o, p.step); }>},
    {.name = "remark",
     .append =
         [](Out& o, const Row& r) {
           append_csv_text(
               o, r.measures ? r.measures->peak_remark : r.measures.error());
         }},
});

void append_row(std::string& out, const SkillRow& row) {
  core::append_joined(out, columns, ",",
                      [&row](std::string& cell, const Column& column) {
                        column.append(cell, row);
                      });
  out += "\r\n";
}

}  // namespace

std::expected<void, Error> write_skill_csv(std::ostream& out,
                                           std::span<const SkillRow> rows,
                                           const core::StopToken& stop) {
  return detail::write_rows(
      out,
      core::joined(columns | std::views::transform(&Column::name), ",") +
          "\r\n",
      rows, rows_at_once, append_row, stop);
}

}  // namespace mov::io
