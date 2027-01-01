// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the reader and the writer of sessions share: the format's words
// (docs/session-format.md) and the accounting of its limits. Private to
// mov::io.

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/enum_table.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/session.hpp"

namespace mov::io::detail::session {

using catalog::token_of;
using catalog::TokenRow;
using catalog::value_of;

inline constexpr std::array unit_tokens{
    TokenRow<core::UnitSystem>{.value = core::UnitSystem::metric,
                               .token = "metric"},
    TokenRow<core::UnitSystem>{.value = core::UnitSystem::english,
                               .token = "english"}};
inline constexpr std::array role_tokens{
    TokenRow<SessionRole>{.value = SessionRole::model, .token = "model"},
    TokenRow<SessionRole>{.value = SessionRole::observations,
                          .token = "observations"}};
inline constexpr std::array line_tokens{
    TokenRow<LineStyle>{.value = LineStyle::solid, .token = "solid"},
    TokenRow<LineStyle>{.value = LineStyle::long_dashes,
                        .token = "long_dashes"},
    TokenRow<LineStyle>{.value = LineStyle::dotted, .token = "dotted"}};
inline constexpr std::array datum_by_tokens{
    TokenRow<DatumPickedBy>{.value = DatumPickedBy::by_default,
                            .token = "default"},
    TokenRow<DatumPickedBy>{.value = DatumPickedBy::follows_run,
                            .token = "run"},
    TokenRow<DatumPickedBy>{.value = DatumPickedBy::user, .token = "user"}};
inline constexpr std::array mark_unit_tokens{
    TokenRow<core::MarkUnit>{.value = core::MarkUnit::meter, .token = "m"},
    TokenRow<core::MarkUnit>{.value = core::MarkUnit::foot, .token = "ft"}};
inline constexpr std::array intercept_tokens{
    TokenRow<core::Intercept>{.value = core::Intercept::free, .token = "free"},
    TokenRow<core::Intercept>{.value = core::Intercept::through_origin,
                              .token = "through_zero"}};
inline constexpr std::array measure_tokens{
    TokenRow<SeriesMeasure>{.value = SeriesMeasure::observed,
                            .token = "observed"},
    TokenRow<SeriesMeasure>{.value = SeriesMeasure::predicted,
                            .token = "predicted"},
    TokenRow<SeriesMeasure>{.value = SeriesMeasure::residual,
                            .token = "residual"}};
/// The measures that name a layer.
inline constexpr std::string_view model_token{"model"};
inline constexpr std::string_view model_minus_observed_token{
    "model_minus_observed"};
inline constexpr std::array answer_role_tokens{
    TokenRow<AnswerRole>{.value = AnswerRole::observed, .token = "observed"},
    TokenRow<AnswerRole>{.value = AnswerRole::predicted, .token = "predicted"},
    TokenRow<AnswerRole>{.value = AnswerRole::other, .token = "other"}};

static_assert(catalog::in_enumerator_order(unit_tokens) and
              catalog::in_enumerator_order(role_tokens) and
              catalog::in_enumerator_order(line_tokens) and
              catalog::in_enumerator_order(datum_by_tokens) and
              catalog::in_enumerator_order(mark_unit_tokens) and
              catalog::in_enumerator_order(intercept_tokens) and
              catalog::in_enumerator_order(measure_tokens) and
              catalog::in_enumerator_order(answer_role_tokens));

// ---- a CO-OPS product ----------------------------------------------------

/// `product` and `interval`, in the words of the CLI's --product and
/// --interval (docs/cli.md), but for the wind, which the application asks for
/// whole. No interval for the air gap, which has one only.
struct ProductText {
  std::string_view product;
  std::optional<std::string_view> interval{};
  friend constexpr bool operator==(const ProductText&,
                                   const ProductText&) = default;
};

/// "6m", "1h": a cadence that a product of ours has.
[[nodiscard]] constexpr std::string_view interval_token(
    std::chrono::minutes cadence) noexcept {
  switch (cadence.count()) {
    case 1:
      return "1m";
    case 5:
      return "5m";
    case 6:
      return "6m";
    case 10:
      return "10m";
    case 15:
      return "15m";
    case 30:
      return "30m";
    default:
      return "1h";
  }
}

// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr ProductText text_of(
    const core::coops::ProductChoice& choice) noexcept {
  using namespace core::coops;
  return std::visit(
      core::Overloaded{
          [](ObservedLevel o) {
            return ProductText{.product = "water_level",
                               .interval = interval_token(cadence(o.series))};
          },
          [](PredictedLevel p) {
            return ProductText{.product = "predictions",
                               .interval = interval_token(cadence(p.interval))};
          },
          [](ObservedVsPredicted p) {
            return ProductText{
                .product = "observed_vs_predicted",
                .interval = interval_token(cadence(observed(p.grid)))};
          },
          [](Meteorological m) {
            return ProductText{
                .product = token_of(catalog::met_tokens, m.product),
                .interval = interval_token(cadence(m.interval.get()))};
          },
          [](AirGap /*gap*/) { return ProductText{.product = "air_gap"}; }},
      choice);
}

/// Every product with every interval it has.
inline constexpr auto every_product = [] {
  using namespace core::coops;
  constexpr std::array predicted_intervals{
      PredictionInterval::one,     PredictionInterval::five,
      PredictionInterval::six,     PredictionInterval::ten,
      PredictionInterval::fifteen, PredictionInterval::thirty,
      PredictionInterval::sixty};
  constexpr std::array grids{PairedGrid::six_minute, PairedGrid::hourly};
  constexpr std::array met_intervals{MetInterval::six_minute,
                                     MetInterval::hourly};
  constexpr std::size_t count = every_observed.size() +
                                predicted_intervals.size() + grids.size() +
                                (every_met.size() * met_intervals.size()) + 1;
  std::array<std::optional<ProductChoice>, count> rows{};
  auto out = rows.begin();
  out = std::ranges::transform(every_observed, out, [](Observed series) {
          return ObservedLevel{.series = series};
        }).out;
  out = std::ranges::transform(predicted_intervals, out,
                               [](PredictionInterval interval) {
                                 return PredictedLevel{.interval = interval};
                               })
            .out;
  out = std::ranges::transform(grids, out, [](PairedGrid grid) {
          return ObservedVsPredicted{.grid = grid};
        }).out;
  for (const MetInterval interval : met_intervals) {
    out = std::ranges::transform(every_met, out, [interval](Met product) {
            return Meteorological{.product = product, .interval = interval};
          }).out;
  }
  *out = AirGap{};
  return rows;
}();
static_assert(std::ranges::all_of(every_product, [](const auto& row) {
  return row and
         std::ranges::count_if(every_product, [&row](const auto& other) {
           return other and text_of(*other) == text_of(*row);
         }) == 1;
}));

/// The product of these words; nullopt for a word, or two together, that no
/// product has.
[[nodiscard]] constexpr std::optional<core::coops::ProductChoice> product_of(
    const ProductText& text) noexcept {
  const auto row =
      std::ranges::find_if(every_product, [&text](const auto& product) {
        return product and text_of(*product) == text;
      });
  if (row == every_product.end()) {
    return std::nullopt;
  }
  return *row;
}

// ---- a file's kind -------------------------------------------------------

/// The kinds of file that a layer of stations comes from.
inline constexpr std::array station_kinds{
    FileType::station_netcdf,        FileType::foreign_cf_netcdf,
    FileType::legacy_station_netcdf, FileType::adcirc_netcdf,
    FileType::dflow_netcdf,          FileType::imeds,
    FileType::adcirc_ascii};

/// Whether `name` names a file and no folder: what a session keeps of where a
/// layer came from.
[[nodiscard]] constexpr bool is_file_name(std::string_view name) noexcept {
  return name.find_first_of("/\\") == std::string_view::npos;
}

/// Whether a station has two places among `members`, whatever is asked of it.
[[nodiscard]] inline bool is_station_twice(
    std::span<const std::optional<ComparedStation>> members) {
  const std::vector<SessionStation> stations = core::filter_map(
      members, [](const std::optional<ComparedStation>& member) {
        return member.transform(
            [](const ComparedStation& m) { return station_of(m.station); });
      });
  return std::ranges::any_of(stations, [&stations](const SessionStation& s) {
    return std::ranges::count(stations, s) > 1;
  });
}

/// The lowest minor version that has all that `session` uses, which is the one
/// that is written: an older reader takes a file that has nothing new to it.
/// A word or a member of a later version is asked for here. A quantity that the
/// registry gains is one in two places: `stated.quantity`, and the `column` of
/// an NDBC station. As a column's own quantity it needs no new version, since a
/// token that a reader does not know is the file's own there.
[[nodiscard]] constexpr unsigned minor_of(
    const SessionFile& /*session*/) noexcept {
  return 0;
}

// ---- samples -------------------------------------------------------------

/// Calls `f(first, count)` for each longest run of dry samples.
template <std::invocable<std::size_t, std::size_t> F>
constexpr void for_each_dry_run(std::span<const core::Sample> samples, F f) {
  // A loop with a word: each search starts where the last one ended.
  auto from = samples.begin();
  while (true) {
    const auto first =
        std::ranges::find_if(from, samples.end(), &core::Sample::is_dry);
    if (first == samples.end()) {
      return;
    }
    from =
        std::ranges::find_if_not(first, samples.end(), &core::Sample::is_dry);
    f(static_cast<std::size_t>(first - samples.begin()),
      static_cast<std::size_t>(from - first));
  }
}

// ---- an axis -------------------------------------------------------------

/// Times at one step, which is at least 1 ms.
struct AxisRun {
  core::Time start;
  std::chrono::milliseconds step;
  std::size_t count;
  friend constexpr bool operator==(const AxisRun&, const AxisRun&) = default;
};

/// The longest run that `times` starts with, at the step of the first two; one
/// time is a run of 1 ms. Precondition: `times` increase, and there is one.
[[nodiscard]] constexpr AxisRun first_run(
    std::span<const core::Time> times) noexcept {
  if (times.size() == 1) {
    return AxisRun{
        .start = times[0], .step = std::chrono::milliseconds{1}, .count = 1};
  }
  const auto step = times[1] - times[0];
  const auto last = std::ranges::adjacent_find(
      times, [step](core::Time a, core::Time b) { return b - a != step; });
  return AxisRun{.start = times[0],
                 .step = step,
                 .count = last == times.end()
                              ? times.size()
                              : static_cast<std::size_t>(
                                    std::distance(times.begin(), last)) +
                                    1};
}

/// Calls `f` with each run of `times`, one after the other.
template <std::invocable<const AxisRun&> F>
constexpr void for_each_run(std::span<const core::Time> times, F f) {
  while (not times.empty()) {
    const AxisRun run = first_run(times);
    f(run);
    times = times.subspan(run.count);
  }
}

[[nodiscard]] constexpr std::size_t run_count(
    std::span<const core::Time> times) {
  std::size_t runs = 0;
  for_each_run(times, [&runs](const AxisRun& /*run*/) { ++runs; });
  return runs;
}

// ---- memory --------------------------------------------------------------

inline constexpr std::uint64_t value_bytes = 16;
inline constexpr std::uint64_t time_bytes = 8;
inline constexpr std::uint64_t axis_bytes = 64;
/// Besides its values: also a series without any has a line of its own.
inline constexpr std::uint64_t series_bytes = 64;
inline constexpr std::uint64_t mark_bytes = 48;
static_assert(sizeof(core::Sample) == value_bytes and
              sizeof(core::Time) == time_bytes and
              sizeof(core::HighWaterMark) == mark_bytes);

/// Adds up what a session takes, and says when it is too much. Items are
/// counted before they are made, and no count is so large that the sum could
/// overflow.
class MemoryBudget {
 public:
  explicit constexpr MemoryBudget(std::uint64_t limit) noexcept
      : left_{limit} {}

  /// Adds `items` of `item_bytes` each; false, and nothing added, past the
  /// limit.
  [[nodiscard]] constexpr bool take(std::uint64_t items,
                                    std::uint64_t item_bytes) noexcept {
    if (items > left_ / item_bytes) {
      return false;
    }
    left_ -= items * item_bytes;
    return true;
  }

  friend constexpr bool operator==(const MemoryBudget&,
                                   const MemoryBudget&) = default;

 private:
  std::uint64_t left_;
};

/// session_load of all its layers and answers.
[[nodiscard]] std::uint64_t data_load(const SessionFile& session);

// ---- text ----------------------------------------------------------------

/// The bytes that a layer takes in line 2, with the comma after it.
[[nodiscard]] std::uint64_t layer_size(const SessionLayer& layer);
/// The bytes of line 2 and of an answer's line as they are written, the line
/// end included. Little memory, however long: the text is not kept.
[[nodiscard]] std::uint64_t header_line_size(const SessionFile& session);
[[nodiscard]] std::uint64_t answer_line_size(const SessionAnswer& answer);

// The most that is written, in bytes, so that no other line needs a look at
// its text: what the counts and the memory allow is within the limits.

/// "-1.2345678901234567e-308,"; a dry sample's "null," and its run are less.
inline constexpr std::uint64_t value_text = 25;
/// Five numbers in brackets, and a comma.
inline constexpr std::uint64_t mark_text = (5 * value_text) + 2;
/// "[-9007199254740991,18014398509481982,4194304],".
inline constexpr std::uint64_t run_text = 46;
/// What is around the values, marks or runs of a line.
inline constexpr std::uint64_t frame_text = 96;

static_assert(frame_text + (session_limits::values * value_text) <=
              session_limits::line_bytes);
static_assert(frame_text + (session_limits::marks * mark_text) <=
              session_limits::line_bytes);
static_assert(frame_text + (session_limits::axis_runs * run_text) <=
              session_limits::line_bytes);
// All together, three times the memory at most: a run has two times or more,
// but for an axis' last. Lines of no marks take none.
static_assert(value_text <= 3 * value_bytes and mark_text <= 3 * mark_bytes and
              run_text <= 3 * 2 * time_bytes and
              frame_text <= 3 * series_bytes and
              frame_text + run_text <= 3 * axis_bytes);
static_assert(session_limits::first_line_bytes +
                  session_limits::header_line_bytes +
                  (session_limits::layers * frame_text) +
                  (3 * session_limits::memory_bytes) <=
              session_limits::text_bytes);

}  // namespace mov::io::detail::session
