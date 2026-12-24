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
#include "mov/view/network_rows.hpp"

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

/// The calendar days a range may touch at a station: from `earliest`
/// (nullopt: from any day) to `latest` (nullopt: to any day). The Range
/// field's calendar disables the others, and a typed or carried-over day
/// outside them is a DayProblem, so one rule holds for all three. `latest`
/// is today, or nullopt for a product that includes_predictions: the CO-OPS
/// API's documentation (https://api.tidesandcurrents.noaa.gov/api/prod/)
/// limits a predictions request's length to a year, which the fetch's
/// windows keep to, and says nothing of how far ahead one may reach.
/// (Tried 2026-12-23: 2100 was answered; 2200 was "no data".)
struct DayLimits {
  std::optional<std::chrono::sys_days> earliest;
  std::optional<std::chrono::sys_days> latest;
  friend constexpr bool operator==(const DayLimits&,
                                   const DayLimits&) = default;
};

enum class DayProblem : std::uint8_t {
  before_history,  ///< before the provider's data (history_note says why)
  after_today,     ///< after today, and the product has no predictions
};

/// What is wrong with a range that touches `day`; nullopt for nothing.
[[nodiscard]] constexpr std::optional<DayProblem> day_problem(
    std::chrono::sys_days day, const DayLimits& limits) noexcept {
  if (limits.earliest and day < *limits.earliest) {
    return DayProblem::before_history;
  }
  if (limits.latest and day > *limits.latest) {
    return DayProblem::after_today;
  }
  return std::nullopt;
}

/// Why the days before earliest_day are disabled, naming the network:
/// "PEGELONLINE keeps 31 days", "NDBC data begin in 1970"; empty for
/// FullHistory.
[[nodiscard]] std::string history_note(std::string_view network,
                                       const HistoryLimit& limit);

}  // namespace mov::view
