// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/usgs_series_menu.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/menu_rows.hpp"

namespace mov::view {

namespace {

namespace usgs = core::usgs;

/// Where a parameter sorts: its place in the default order, the others
/// after it.
[[nodiscard]] std::size_t rank_of(const usgs::ParameterCode& parameter) {
  const auto& order = usgs::default_parameter_order;
  return static_cast<std::size_t>(std::ranges::find(order, parameter) -
                                  order.begin());
}

/// Where a group sorts: its place in usgs_group_order.
[[nodiscard]] std::size_t group_rank(std::string_view group) {
  return static_cast<std::size_t>(std::ranges::find(usgs_group_order, group) -
                                  usgs_group_order.begin());
}

[[nodiscard]] std::string detail_of(const usgs::SeriesInfo& latest) {
  std::string detail{latest.parameter.view()};
  const auto add = [&detail](std::string_view part) {
    if (not part.empty()) {
      detail += " · ";
      detail += part;
    }
  };
  if (latest.unit) {
    add(core::symbol(*latest.unit));
  }
  if (latest.sublocation) {
    add(latest.sublocation->view());
  }
  add(latest.description);
  return detail;
}

/// Whether the series' last value is older than usgs_current_within
/// before `today` (an ongoing series, with no last day, is current).
[[nodiscard]] bool dormant(const usgs::SeriesInfo& latest,
                           std::chrono::sys_days today) {
  const auto last = latest.validity.last();
  return last and *last < today - core::usgs_current_within;
}

[[nodiscard]] UsgsSeriesRow series_row(const usgs::SiteSeries& site,
                                       const usgs::SeriesKey& key,
                                       std::chrono::sys_days today) {
  // A key has at least one Primary epoch (SeriesSet::keys); the latest
  // names the series as USGS names it now.
  const usgs::SeriesInfo& latest = site.series().epochs(key).back();
  const bool is_dormant = dormant(latest, today);
  return {
      .series = {.parameter = key.parameter, .sublocation = key.sublocation},
      .label = latest.parameter_name,
      .detail = detail_of(latest),
      .group = is_dormant ? usgs_dormant_group : usgs_group_of(key.parameter),
      .dormant = is_dormant};
}

}  // namespace

std::string_view usgs_group_of(const usgs::ParameterCode& parameter) noexcept {
  const auto row = std::ranges::lower_bound(
      usgs_parameter_groups, parameter.view(), {}, &UsgsParameterGroup::code);
  if (row == usgs_parameter_groups.end() or row->code != parameter.view()) {
    return usgs_other_group;
  }
  return row->group;
}

std::vector<UsgsSeriesRow> usgs_series_rows(const usgs::SiteSeries& site,
                                            std::chrono::sys_days today) {
  const std::vector<usgs::SeriesKey> keys = core::to_vector(
      site.series().keys() | std::views::filter([](const usgs::SeriesKey& k) {
        return k.statistic == usgs::StatisticId::instantaneous();
      }));
  std::vector<UsgsSeriesRow> rows = core::to_vector(
      keys | std::views::transform([&site, today](const usgs::SeriesKey& k) {
        return series_row(site, k, today);
      }));
  // Stable: the rows stay in key order (code, then sublocation) within a
  // group and rank.
  std::ranges::stable_sort(rows, {}, [](const UsgsSeriesRow& row) {
    return std::pair{group_rank(row.group), rank_of(row.series.parameter)};
  });
  return rows;
}

UsgsSeriesMenu::UsgsSeriesMenu(usgs::SiteSeries site,
                               std::vector<UsgsSeriesRow> rows,
                               std::optional<std::size_t> chosen)
    : site_{std::move(site)}, rows_{std::move(rows)}, chosen_{chosen} {}

UsgsSeriesMenu UsgsSeriesMenu::adopt(
    usgs::SiteSeries site, const std::optional<usgs::ByParameter>& keep,
    std::chrono::sys_days today) {
  std::vector<UsgsSeriesRow> rows = usgs_series_rows(site, today);
  const auto row = [&rows](const usgs::ByParameter& series) {
    return row_of(rows, series, &UsgsSeriesRow::series);
  };
  const std::optional<std::size_t> chosen = keep.and_then(row).or_else(
      [&] { return usgs::default_series(site).and_then(row); });
  return UsgsSeriesMenu{std::move(site), std::move(rows), chosen};
}

std::optional<usgs::ByParameter> UsgsSeriesMenu::chosen_series() const {
  return chosen_.transform(
      [this](std::size_t row) { return rows_[row].series; });
}

EditEffect UsgsSeriesMenu::choose(std::size_t row) noexcept {
  return choose_row(chosen_, row, rows_.size(), EditEffect::request_edited);
}

}  // namespace mov::view
