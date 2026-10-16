// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data hwm-stats`: MetOceanHWMStats's report (docs/cli.md), from
// io's HWM reader and core's statistics.

#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include "execution.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/units.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::cli {

namespace {

/// Marks per class, indexed by core::HwmCategory (dry first).
using ClassCounts = std::array<std::size_t, 9>;
static_assert(static_cast<std::size_t>(core::HwmCategory::bin7) + 1 ==
              std::tuple_size_v<ClassCounts>);

ClassCounts count_classes(std::span<const core::HighWaterMark> marks,
                          const core::ErrorClasses& classes) {
  ClassCounts counts{};
  for (const core::HighWaterMark& mark : marks) {
    ++counts[static_cast<std::size_t>(core::classify(mark, classes))];
  }
  return counts;
}

std::string_view unit_symbol(core::LengthUnit unit) {
  return unit == core::LengthUnit::foot ? "ft" : "m";
}

/// Everything the report shows, in the unit of the file.
struct Report {
  const core::HwmStats& stats;
  const ClassCounts& counts;
  const core::ErrorClasses& classes;
  core::LengthUnit unit;

  [[nodiscard]] double in_unit(core::Length v) const { return v.as(unit); }
  [[nodiscard]] double slope() const {
    return std::visit([](const auto& fit) { return fit.slope; }, stats.fit);
  }
  [[nodiscard]] std::optional<double> intercept() const {
    return std::visit(
        core::Overloaded{
            [](const core::ThroughOrigin&) { return std::optional<double>{}; },
            [this](const core::Free& f) {
              return std::optional<double>{in_unit(f.intercept)};
            }},
        stats.fit);
  }
  [[nodiscard]] bool through_origin() const {
    return std::holds_alternative<core::ThroughOrigin>(stats.fit);
  }
  /// Break i in the file's unit. Six significant digits: a break given in
  /// feet is stored in metres and comes back with rounding noise.
  [[nodiscard]] std::string break_text(std::size_t i) const {
    return std::format("{:.6g}", in_unit(classes.breaks()[i]));
  }
};

std::string or_na(const std::optional<double>& value, std::string_view unit) {
  if (not value) {
    return "n/a";
  }
  return unit.empty() ? std::format("{:.6f}", *value)
                      : std::format("{:.6f} {}", *value, unit);
}

/// The class rows: `[a, b)` ranges, open at both ends, then dry.
std::string class_rows(const Report& r) {
  const std::size_t bins = r.classes.breaks().size() + 1;
  std::string out;
  for (std::size_t bin = 0; bin < bins; ++bin) {
    const std::string low = bin == 0 ? "-inf" : r.break_text(bin - 1);
    const std::string high = bin + 1 == bins ? "inf" : r.break_text(bin);
    out += std::format("  {:<24}{}\n", std::format("[{}, {})", low, high),
                       r.counts[bin + 1]);
  }
  out += std::format("  {:<24}{}\n", "dry", r.counts[0]);
  return out;
}

std::string text_report(const Report& r) {
  const std::string_view unit = unit_symbol(r.unit);
  const std::string intercept = r.through_origin() ? "0 (through the origin)"
                                                   : or_na(r.intercept(), unit);
  std::string out =
      std::format("Processed {} high water marks. [Ignored {} dry locations]\n",
                  r.stats.total, r.stats.total - r.stats.wet);
  out += std::format("Regression Line Slope:     {:.6f}\n", r.slope());
  out += std::format("Regression Line Intercept: {}\n", intercept);
  out += std::format("Correlation (R2):          {}\n",
                     or_na(r.stats.r_squared, ""));
  out += std::format("Mean Error:                {:.6f} {}\n",
                     r.in_unit(r.stats.mean_error), unit);
  out += std::format("Standard Deviation:        {}\n",
                     or_na(r.stats.error_stddev.transform(
                               [&](core::Length v) { return r.in_unit(v); }),
                           unit));
  out += std::format("\nError Classes (modeled - observed, {}):\n", unit);
  out += class_rows(r);
  return out;
}

std::string json_number(const std::optional<double>& value) {
  return value ? std::format("{}", *value) : std::string{"null"};
}

std::string json_report(const Report& r) {
  std::string breaks;
  std::string counts;
  for (std::size_t i = 0; i < r.classes.breaks().size(); ++i) {
    breaks += std::format("{}{}", i == 0 ? "" : ",", r.break_text(i));
  }
  for (std::size_t bin = 1; bin < r.counts.size(); ++bin) {
    counts += std::format("{}{}", bin == 1 ? "" : ",", r.counts[bin]);
  }
  return std::format(
      "{{\"format\":\"metoceanviewer-hwm-stats\",\"version\":\"1.0\","
      "\"unit\":\"{}\",\"marks\":{},\"wet\":{},\"dry\":{},\"fit\":\"{}\","
      "\"slope\":{},\"intercept\":{},\"r_squared\":{},\"mean_error\":{},"
      "\"error_stddev\":{},\"classes\":{{\"breaks\":[{}],\"counts\":[{}],"
      "\"dry\":{}}}}}\n",
      unit_symbol(r.unit), r.stats.total, r.stats.wet,
      r.stats.total - r.stats.wet,
      r.through_origin() ? "through_origin" : "free", json_number(r.slope()),
      json_number(r.intercept()), json_number(r.stats.r_squared),
      json_number(r.in_unit(r.stats.mean_error)),
      json_number(r.stats.error_stddev.transform(
          [&](core::Length v) { return r.in_unit(v); })),
      breaks, counts, r.counts[0]);
}

/// No wet mark is "no data" (exit 3); the other refusals are failures.
RunOutcome outcome_of(const core::HwmStatsError& error) {
  return std::holds_alternative<core::NoWetMarks>(error) ? RunOutcome::no_data
                                                         : RunOutcome::failed;
}

}  // namespace

Execution execute(const HwmStatsCommand& command, const Context& context) {
  const io::ReadContext read_context{.limits = {},
                                     .stop = context.services.interrupted};
  const auto read = io::read_hwm_csv(command.input, command.unit, read_context);
  if (not read) {
    context.reporter.report(describe(read.error(), command.input));
    return Execution{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : read->warnings) {
    context.reporter.report(describe(warning, command.input));
  }
  const auto stats = core::hwm_stats(read->value, command.intercept);
  if (not stats) {
    context.reporter.report(describe(stats.error(), command.input));
    return Execution{.outcome = outcome_of(stats.error())};
  }
  const ClassCounts counts = count_classes(read->value, command.classes);
  const Report report{.stats = *stats,
                      .counts = counts,
                      .classes = command.classes,
                      .unit = command.unit};
  return Execution{.outcome = RunOutcome::ok,
                   .standard_output = command.format == ReportFormat::text
                                          ? text_report(report)
                                          : json_report(report)};
}

}  // namespace mov::cli
