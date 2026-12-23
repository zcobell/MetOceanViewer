// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/station.hpp"
#include "mov/fetch/plan/ndbc.hpp"
#include "mov/view/network_rows.hpp"

/// How far back each provider's data reach (docs/gui-design.md section
/// 4.7): the Range field's calendar disables the days before, with the
/// reason. One row per catalog provider, in network_table's order, so a new
/// network is one more row (decision 105).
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

[[nodiscard]] constexpr bool history_table_follows_network_table() noexcept {
  return std::ranges::equal(history_table, network_table, {},
                            &HistoryRow::source, &NetworkInfo::source);
}
static_assert(history_table_follows_network_table(),
              "history_table has a row per network_table row, in its order");

}  // namespace detail

/// The history limit of `source`; nullopt for a source that is no catalog
/// provider (a project file).
[[nodiscard]] constexpr std::optional<HistoryLimit> history_limit(
    core::DataSource source) noexcept {
  const auto index = network_index(source);
  if (not index) {
    return std::nullopt;
  }
  return history_table[*index].limit;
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

/// Why the days before earliest_day are disabled, naming the network:
/// "PEGELONLINE keeps 31 days", "NDBC data begin in 1970"; empty for
/// FullHistory.
[[nodiscard]] std::string history_note(std::string_view network,
                                       const HistoryLimit& limit);

}  // namespace mov::view
