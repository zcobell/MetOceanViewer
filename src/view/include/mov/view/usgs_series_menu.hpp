// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/view/edit_effect.hpp"

/// The Details bar's USGS series menu (docs/gui-design.md sections 4.3
/// and 4.7): the site's continuous series, known only once the selection's
/// fetch has the site's metadata (the app's Query::adopt), in groups.
namespace mov::view {

/// The USGS series menu's groups, as their headings read, in menu order.
/// USGS's own parameter groups (`parameter_group_code` of the
/// parameter-codes collection: INF, PHY, ...) sort water-quality samples
/// for reports and are not on a series' metadata
/// (`time-series-metadata`, checked 2026-12-22), so the groups are ours:
/// usgs_parameter_groups.
inline constexpr std::string_view usgs_flow_group = "Water level and flow";
inline constexpr std::string_view usgs_quality_group = "Water quality";
inline constexpr std::string_view usgs_weather_group = "Weather";
inline constexpr std::string_view usgs_other_group = "Other";
/// The last group: series whose last value is older than
/// core::usgs_current_within (decision 92's rule), shown closed.
inline constexpr std::string_view usgs_dormant_group = "No data in 30 days";

/// A parameter code's group in the series menu.
struct UsgsParameterGroup {
  std::string_view code;
  std::string_view group;
};

/// The common continuous parameters' groups; any other code is in
/// usgs_other_group. Sorted by code.
inline constexpr std::array usgs_parameter_groups{
    UsgsParameterGroup{.code = "00010", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00011", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00020", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00021", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00025", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00035", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00036", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00045", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00052", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "00055", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "00060", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "00061", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "00065", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "00095", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00300", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00301", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00400", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "00480", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "30207", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "30208", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "32295", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "32315", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "32316", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "32319", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "61728", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "62608", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "62614", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "62615", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "62619", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "62620", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "63675", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "63680", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "72019", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "72020", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "72137", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "72255", .group = usgs_flow_group},
    UsgsParameterGroup{.code = "82127", .group = usgs_weather_group},
    UsgsParameterGroup{.code = "90860", .group = usgs_quality_group},
    UsgsParameterGroup{.code = "99133", .group = usgs_quality_group},
};
static_assert(std::ranges::is_sorted(usgs_parameter_groups, std::ranges::less{},
                                     &UsgsParameterGroup::code) and
              std::ranges::adjacent_find(usgs_parameter_groups, {},
                                         &UsgsParameterGroup::code) ==
                  usgs_parameter_groups.end());

/// The groups in menu order; usgs_group_rank is a place in it.
inline constexpr std::array usgs_group_order{
    usgs_flow_group, usgs_quality_group, usgs_weather_group, usgs_other_group,
    usgs_dormant_group};

/// The group of `parameter` (usgs_parameter_groups, else usgs_other_group).
[[nodiscard]] std::string_view usgs_group_of(
    const core::usgs::ParameterCode& parameter) noexcept;

/// One row of the series menu: one logical series of the site (decision
/// 37), continuous values of a parameter at a sublocation.
struct UsgsSeriesRow {
  core::usgs::ByParameter series;
  /// USGS's parameter name ("Gage height, ft"), from the series' latest
  /// epoch. Text from outside: shown as plain text.
  std::string label;
  /// What tells two series apart: the parameter code, the unit, the
  /// sublocation and USGS's web description, " · " between those it has
  /// ("00065 · ft · Tailwater · Lock 3").
  std::string detail;
  /// The row's group: usgs_group_of the parameter, or usgs_dormant_group.
  std::string_view group;
  /// No value within core::usgs_current_within of the day the menu was
  /// made: the series' latest epoch ended before then.
  bool dormant = false;
  friend bool operator==(const UsgsSeriesRow&, const UsgsSeriesRow&) = default;
};

/// The rows of the site's continuous logical series (statistic 00011) as
/// of `today`, by group (usgs_group_order; the dormant ones last); in a
/// group, those of core::usgs::default_parameter_order first, in its
/// order, then the others in parameter-code order; each parameter's
/// sublocations in key order (the main sensor first). Daily series have no
/// row: the Details bar asks continuous values only (decision 34).
[[nodiscard]] std::vector<UsgsSeriesRow> usgs_series_rows(
    const core::usgs::SiteSeries& site, std::chrono::sys_days today);

/// A USGS site's series once they are known: the site's series, their
/// menu, and the chosen row, if any. Nothing is chosen when there is
/// nothing to ask (core::usgs::default_series gives no row: the site has
/// none of the map's parameters now), until the user chooses a row.
/// Invariant: a chosen row is one of the menu's. A moved-from menu is
/// valid but unspecified: only assign to it or destroy it.
class UsgsSeriesMenu {
 public:
  /// The menu of `site` as of `today` (usgs_series_rows) with `keep`
  /// chosen where the menu has it (the user's series, when the site's
  /// series are fetched again), else core::usgs::default_series's (the
  /// series the fetch asks first).
  [[nodiscard]] static UsgsSeriesMenu adopt(
      core::usgs::SiteSeries site,
      const std::optional<core::usgs::ByParameter>& keep,
      std::chrono::sys_days today);

  [[nodiscard]] const core::usgs::SiteSeries& site() const& noexcept {
    return site_;
  }
  const core::usgs::SiteSeries& site() const&& = delete;
  [[nodiscard]] std::span<const UsgsSeriesRow> rows() const& noexcept {
    return rows_;
  }
  std::span<const UsgsSeriesRow> rows() const&& = delete;
  [[nodiscard]] std::optional<std::size_t> chosen_row() const noexcept {
    return chosen_;
  }
  /// The chosen row's series.
  [[nodiscard]] std::optional<core::usgs::ByParameter> chosen_series() const;

  /// Chooses row `row`: request_edited, unchanged, or no_such_row.
  EditEffect choose(std::size_t row) noexcept;

  friend bool operator==(const UsgsSeriesMenu&,
                         const UsgsSeriesMenu&) = default;

 private:
  UsgsSeriesMenu(core::usgs::SiteSeries site, std::vector<UsgsSeriesRow> rows,
                 std::optional<std::size_t> chosen);

  core::usgs::SiteSeries site_;
  std::vector<UsgsSeriesRow> rows_;
  std::optional<std::size_t> chosen_;
};

}  // namespace mov::view
