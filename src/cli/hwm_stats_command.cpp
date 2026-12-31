// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `metocean-data hwm-stats`: MetOceanHWMStats's report (docs/cli.md), from
// io's HWM reader and core's statistics.

#include <array>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "commands.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/outcome.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/units.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::cli {

namespace {

/// Marks per class: the dry ones, and the wet ones per error bin (bin 0
/// below the first break, bin 7 at or above the last).
class ClassCounts {
 public:
  static constexpr std::size_t bin_count = 8;

  void add(core::HwmCategory category) {
    if (category == core::HwmCategory::dry) {
      ++dry_;
      return;
    }
    // bin0 ... bin7 follow dry in the enumeration.
    ++bins_[static_cast<std::size_t>(category) - 1];
  }
  [[nodiscard]] std::size_t dry() const noexcept { return dry_; }
  [[nodiscard]] std::size_t in_bin(std::size_t bin) const {
    return bins_.at(bin);
  }

 private:
  std::size_t dry_{0};
  std::array<std::size_t, bin_count> bins_{};
};
static_assert(static_cast<std::size_t>(core::HwmCategory::bin7) ==
              ClassCounts::bin_count);

ClassCounts count_classes(std::span<const core::HighWaterMark> marks,
                          const core::ErrorClasses& classes) {
  ClassCounts counts;
  for (const core::HighWaterMark& mark : marks) {
    counts.add(core::classify(mark, classes));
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
  const ClassBreaks& breaks;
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
  [[nodiscard]] std::optional<double> error_stddev() const {
    return stats.error_stddev.transform(
        [this](core::Length v) { return in_unit(v); });
  }
  [[nodiscard]] bool through_origin() const {
    return std::holds_alternative<core::ThroughOrigin>(stats.fit);
  }
  /// Break i as the user gave it (or the default), shortest round trip.
  [[nodiscard]] std::string break_text(std::size_t i) const {
    return std::format("{}", breaks.as_given().at(i));
  }
};

/// A number, or "n/a" for one that does not exist.
std::string or_na(const std::optional<double>& value) {
  return value ? std::format("{:.6f}", *value) : std::string{"n/a"};
}

/// A length in `unit`, or "n/a".
std::string or_na(const std::optional<double>& value, std::string_view unit) {
  return value ? std::format("{:.6f} {}", *value, unit) : std::string{"n/a"};
}

/// The class rows: `[a, b)` ranges, open at both ends, then dry.
std::string class_rows(const Report& r) {
  constexpr std::size_t bins = ClassCounts::bin_count;
  std::string out;
  for (std::size_t bin = 0; bin < bins; ++bin) {
    const std::string low = bin == 0 ? "-inf" : r.break_text(bin - 1);
    const std::string high = bin + 1 == bins ? "inf" : r.break_text(bin);
    out += std::format("  {:<24}{}\n", std::format("[{}, {})", low, high),
                       r.counts.in_bin(bin));
  }
  out += std::format("  {:<24}{}\n", "dry", r.counts.dry());
  return out;
}

/// What R² is called. In a fit through the origin it is about zero, not about
/// the mean of the heights, and so is another quantity.
constexpr std::string_view r_squared_through_origin = "Correlation (R2):";
constexpr std::string_view r_squared_with_intercept = "Correlation (R2):";

std::string text_report(const Report& r) {
  const std::string_view unit = unit_symbol(r.unit);
  const std::string intercept = r.through_origin() ? "0 (through the origin)"
                                                   : or_na(r.intercept(), unit);
  std::string out =
      std::format("Processed {} high water marks. [Ignored {} dry locations]\n",
                  r.stats.total, r.stats.total - r.stats.wet);
  out += std::format("Regression Line Slope:     {:.6f}\n", r.slope());
  out += std::format("Regression Line Intercept: {}\n", intercept);
  out += std::format(
      "{:<27}{}\n",
      r.through_origin() ? r_squared_through_origin : r_squared_with_intercept,
      or_na(r.stats.r_squared));
  out += std::format("Mean Error:                {:.6f} {}\n",
                     r.in_unit(r.stats.mean_error), unit);
  out += std::format("Standard Deviation:        {}\n",
                     or_na(r.error_stddev(), unit));
  out += std::format("\nError Classes (modeled - observed, {}):\n", unit);
  out += class_rows(r);
  return out;
}

std::string json_number(const std::optional<double>& value) {
  return value ? std::format("{}", *value) : std::string{"null"};
}

std::string json_report(const Report& r) {
  const std::string breaks = core::joined(
      std::views::iota(std::size_t{0}, r.breaks.as_given().size()) |
          std::views::transform(
              [&r](std::size_t i) { return r.break_text(i); }),
      ",");
  const std::string counts = core::joined(
      std::views::iota(std::size_t{0}, ClassCounts::bin_count), ",",
      [&r](std::string& out, std::size_t bin) {
        std::format_to(std::back_inserter(out), "{}", r.counts.in_bin(bin));
      });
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
      json_number(r.in_unit(r.stats.mean_error)), json_number(r.error_stddev()),
      breaks, counts, r.counts.dry());
}

/// No wet mark is "no data" (exit 3); the other refusals are failures.
RunOutcome outcome_of(const core::HwmStatsError& error) {
  return std::holds_alternative<core::NoWetMarks>(error) ? RunOutcome::no_data
                                                         : RunOutcome::failed;
}

}  // namespace

CommandResult execute(const HwmStatsCommand& command, const Context& context) {
  const io::ReadContext read_context{.limits = {},
                                     .stop = context.services.interrupted};
  const auto read = io::read_hwm_csv(command.input, command.unit, read_context);
  if (not read) {
    context.reporter.report(describe(read.error(), command.input));
    return CommandResult{.outcome = RunOutcome::failed};
  }
  for (const io::Warning& warning : read->warnings) {
    context.reporter.report(describe(warning, command.input));
  }
  const auto stats = core::hwm_stats(read->value, command.intercept);
  if (not stats) {
    context.reporter.report(describe(stats.error(), command.input));
    return CommandResult{.outcome = outcome_of(stats.error())};
  }
  const ClassCounts counts =
      count_classes(read->value, command.breaks.classes());
  const Report report{.stats = *stats,
                      .counts = counts,
                      .breaks = command.breaks,
                      .unit = command.unit};
  return CommandResult{.outcome = RunOutcome::ok,
                       .standard_output = command.format == ReportFormat::text
                                              ? text_report(report)
                                              : json_report(report)};
}

}  // namespace mov::cli
