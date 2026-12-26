// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/plan/ndbc.hpp"
#include "mov/view/network_table.hpp"

/// How far back each provider's data reach, and which go past today
/// (docs/gui-design.md section 4.7): the Range field's calendar disables the
/// days before, with the reason. One row per network, looked up by its source:
/// a new network adds one (docs/adding-a-network.md; the build fails without
/// it).
namespace mov::view {

/// Everything the provider holds can be asked; nothing is disabled.
struct FullHistory {
  friend constexpr bool operator==(FullHistory, FullHistory) = default;
};

/// A rolling window: the provider keeps the latest `days` only
/// (PEGELONLINE keeps 31 days).
struct KeepsDays {
  std::chrono::days days;
  friend constexpr bool operator==(KeepsDays, KeepsDays) = default;
};

/// The provider's data begin on a fixed day (NDBC's in 1970).
struct BeginsOn {
  std::chrono::sys_days first;
  friend constexpr bool operator==(BeginsOn, BeginsOn) = default;
};

using HistoryLimit = std::variant<FullHistory, KeepsDays, BeginsOn>;

/// One provider's row.
struct HistoryRow {
  core::DataSource source;
  HistoryLimit limit;
};

/// CO-OPS serves each station's whole record and USGS's `continuous`
/// collection reaches into the archive (docs/provider-apis.md §1.5); NDBC's
/// standard meteorological files begin in 1970 (fetch::ndbc::earliest_year).
inline constexpr std::array history_table{
    HistoryRow{.source = core::DataSource::noaa_coops, .limit = FullHistory{}},
    HistoryRow{.source = core::DataSource::usgs, .limit = FullHistory{}},
    HistoryRow{
        .source = core::DataSource::ndbc,
        .limit =
            BeginsOn{.first = std::chrono::sys_days{fetch::ndbc::earliest_year /
                                                    std::chrono::January / 1}}},
};

namespace detail {

/// Every network has exactly one row, in any order.
[[nodiscard]] constexpr bool history_table_covers_networks() noexcept {
  return history_table.size() == every_network.size() and
         std::ranges::all_of(every_network, [](Network n) {
           return std::ranges::count(history_table, n.source(),
                                     &HistoryRow::source) == 1;
         });
}
static_assert(history_table_covers_networks(),
              "history_table has one row per network of network_table");

}  // namespace detail

/// The history limit of `network`.
[[nodiscard]] constexpr const HistoryLimit& history_limit(
    Network network) noexcept {
  // Never the end: history_table_covers_networks.
  return std::ranges::find(history_table, network.source(), &HistoryRow::source)
      ->limit;
}

/// The first day a range may start on under `limit`, as of `today`;
/// nullopt when every day may.
[[nodiscard]] constexpr std::optional<std::chrono::sys_days> earliest_day(
    const HistoryLimit& limit, std::chrono::sys_days today) noexcept {
  if (const auto* keeps = std::get_if<KeepsDays>(&limit)) {
    return today - keeps->days;
  }
  if (const auto* begins = std::get_if<BeginsOn>(&limit)) {
    return begins->first;
  }
  return std::nullopt;
}

/// Whether the CO-OPS product has values after now: tide predictions, alone
/// or beside the observations. Nothing else any network serves does
/// (decision 121).
[[nodiscard]] constexpr bool includes_predictions(
    const core::coops::ProductChoice& choice) noexcept {
  return std::holds_alternative<core::coops::PredictedLevel>(choice) or
         std::holds_alternative<core::coops::ObservedVsPredicted>(choice);
}

/// How far ahead a parameter's data reach.
enum class Horizon : std::uint8_t {
  today,        ///< observations: to today
  predictions,  ///< includes_predictions: prediction_reach past today
};

/// How far past today a range of predictions may end. Our limit, so that a
/// mistyped year does not send hundreds of requests: the CO-OPS API's
/// documentation (https://api.tidesandcurrents.noaa.gov/api/prod/) limits a
/// predictions request's length to a year, which the fetch's windows keep
/// to, and says nothing of how far ahead one may reach. (Tried 2026-12-23:
/// 2100 was answered; 2200 was "no data".)
inline constexpr std::chrono::years prediction_reach{2};

/// The calendar days a range may touch at a station: from `earliest`
/// (nullopt: from any day) to latest_day. The Range field's calendar
/// disables the others, and a typed or carried-over day outside them is a
/// DayProblem, so one rule holds for all three.
struct DayLimits {
  std::optional<std::chrono::sys_days> earliest;
  std::chrono::sys_days today;
  Horizon horizon;
  friend constexpr bool operator==(const DayLimits&,
                                   const DayLimits&) = default;
};

/// The days that at least one of two stations can have data on, as of one
/// today: what a range for several stations may touch (the compare set's).
[[nodiscard]] constexpr DayLimits either(const DayLimits& a,
                                         const DayLimits& b) noexcept {
  return {.earliest = a.earliest and b.earliest
                          ? std::optional{std::min(*a.earliest, *b.earliest)}
                          : std::nullopt,
          .today = a.today,
          .horizon = a.horizon == Horizon::predictions ? a.horizon : b.horizon};
}

enum class DayProblem : std::uint8_t {
  before_history,     ///< before the provider's data (history_note says why)
  after_today,        ///< after today, and the product has no predictions
  after_predictions,  ///< more than prediction_reach after today
};

/// The last day a range may touch: today, or for predictions the same date
/// prediction_reach on (February 29's is the month's last day).
[[nodiscard]] constexpr std::chrono::sys_days latest_day(
    const DayLimits& limits) noexcept {
  if (limits.horizon == Horizon::today) {
    return limits.today;
  }
  const std::chrono::year_month_day today{limits.today};
  const auto on = today + prediction_reach;
  return on.ok() ? std::chrono::sys_days{on}
                 : std::chrono::sys_days{on.year() / on.month() /
                                         std::chrono::last};
}

/// What is wrong with a range that touches `day`; nullopt for nothing.
[[nodiscard]] constexpr std::optional<DayProblem> day_problem(
    std::chrono::sys_days day, const DayLimits& limits) noexcept {
  if (limits.earliest and day < *limits.earliest) {
    return DayProblem::before_history;
  }
  if (day > latest_day(limits)) {
    return limits.horizon == Horizon::today ? DayProblem::after_today
                                            : DayProblem::after_predictions;
  }
  return std::nullopt;
}

/// Why the days before earliest_day are disabled, naming the network:
/// "PEGELONLINE keeps 31 days", "NDBC data begin in 1970"; empty for
/// FullHistory.
[[nodiscard]] std::string history_note(std::string_view network,
                                       const HistoryLimit& limit);

}  // namespace mov::view
