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
    {"run", [](Out& o, const Row& r) { append_csv_text(o, r.run.source); }},
    {"run_station_id",
     [](Out& o, const Row& r) { append_csv_text(o, r.run.id); }},
    {"run_station_name",
     [](Out& o, const Row& r) { append_csv_text(o, r.run.name); }},
    {"run_changes",
     [](Out& o, const Row& r) { append_csv_text(o, r.run_changes); }},
    {"gauge_source",
     [](Out& o, const Row& r) { append_csv_text(o, r.gauge.source); }},
    {"gauge_id", [](Out& o, const Row& r) { append_csv_text(o, r.gauge.id); }},
    {"gauge_name",
     [](Out& o, const Row& r) { append_csv_text(o, r.gauge.name); }},
    {"gauge_changes",
     [](Out& o, const Row& r) { append_csv_text(o, r.gauge_changes); }},
    {"compared_with",
     [](Out& o, const Row& r) { append_csv_text(o, r.compared_with); }},
    {"distance_m",
     [](Out& o, const Row& r) {
       append_number(o, r.distance.as(core::LengthUnit::meter));
     }},
    {"quantity",
     [](Out& o, const Row& r) { append_csv_text(o, core::token(r.quantity)); }},
    {"unit", of_measures<[](Out& o, const Measures& m) {
       append_csv_text(o, core::symbol(m.skill.unit));
     }>},
    {"datum",
     [](Out& o, const Row& r) {
       if (r.datum) {
         o += core::to_string(*r.datum);
       }
     }},
    {"asked_from_utc",
     [](Out& o, const Row& r) { append_csv_time(o, r.asked.begin()); }},
    {"asked_to_utc",
     [](Out& o, const Row& r) { append_csv_time(o, r.asked.end()); }},
    {"times_used",
     [](Out& o, const Row& r) {
       o += r.at_common_times ? "common to all runs" : "its own";
     }},
    {"first_time_utc", of_measures<[](Out& o, const Measures& m) {
       append_csv_time(o, m.first);
     }>},
    {"last_time_utc", of_measures<[](Out& o, const Measures& m) {
       append_csv_time(o, m.last);
     }>},
    {"matched_times", of_measures<[](Out& o, const Measures& m) {
       std::format_to(std::back_inserter(o), "{}", m.matched_times);
     }>},
    {"bias", of_measures<[](Out& o, const Measures& m) {
       append_number(o, m.skill.bias);
     }>},
    {"rmse", of_measures<[](Out& o, const Measures& m) {
       append_number(o, m.skill.rmse);
     }>},
    {"r_squared", of_measures<ratio<&core::Skill::r_squared>>},
    {"willmott_index", of_measures<ratio<&core::Skill::willmott>>},
    {"nash_sutcliffe", of_measures<ratio<&core::Skill::nash_sutcliffe>>},
    {"scatter_index", of_measures<ratio<&core::Skill::scatter_index>>},
    {"peak_observed",
     of_peak<[](Out& o, const Peak& p) { append_number(o, p.observed.value); }>},
    {"peak_observed_first_utc",
     of_peak<[](Out& o, const Peak& p) { append_csv_time(o, p.observed.first); }>},
    {"peak_observed_last_utc",
     of_peak<[](Out& o, const Peak& p) { append_csv_time(o, p.observed.last); }>},
    {"peak_modeled",
     of_peak<[](Out& o, const Peak& p) { append_number(o, p.modeled.value); }>},
    {"peak_modeled_first_utc",
     of_peak<[](Out& o, const Peak& p) { append_csv_time(o, p.modeled.first); }>},
    {"peak_modeled_last_utc",
     of_peak<[](Out& o, const Peak& p) { append_csv_time(o, p.modeled.last); }>},
    {"peak_height_difference",
     of_peak<[](Out& o, const Peak& p) { append_number(o, p.height()); }>},
    {"peak_delay_minutes",
     of_peak<[](Out& o, const Peak& p) { append_minutes(o, p.delay()); }>},
    {"peak_time_step_minutes",
     of_peak<[](Out& o, const Peak& p) { append_minutes(o, p.step); }>},
    {"remark",
     [](Out& o, const Row& r) {
       append_csv_text(
           o, r.measures ? r.measures->peak_withheld : r.measures.error());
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
