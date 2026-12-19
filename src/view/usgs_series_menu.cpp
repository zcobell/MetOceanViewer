// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/usgs_series_menu.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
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

[[nodiscard]] std::string detail_of(const usgs::SeriesInfo& latest) {
  std::string detail;
  if (latest.sublocation) {
    detail = latest.sublocation->view();
  }
  if (not latest.description.empty()) {
    if (not detail.empty()) {
      detail += " · ";
    }
    detail += latest.description;
  }
  return detail;
}

[[nodiscard]] UsgsSeriesRow series_row(const usgs::SiteSeries& site,
                                       const usgs::SeriesKey& key) {
  // A key has at least one Primary epoch (SeriesSet::keys); the latest
  // names the series as USGS names it now.
  const usgs::SeriesInfo& latest = site.series().epochs(key).back();
  return {
      .series = {.parameter = key.parameter, .sublocation = key.sublocation},
      .label = latest.parameter_name,
      .detail = detail_of(latest)};
}

}  // namespace

std::vector<UsgsSeriesRow> usgs_series_rows(const usgs::SiteSeries& site) {
  std::vector<usgs::SeriesKey> keys = core::to_vector(
      site.series().keys() | std::views::filter([](const usgs::SeriesKey& k) {
        return k.statistic == usgs::StatisticId::instantaneous();
      }));
  // Stable: the keys stay in key order within a rank.
  std::ranges::stable_sort(
      keys, {}, [](const usgs::SeriesKey& k) { return rank_of(k.parameter); });
  return core::to_vector(
      keys | std::views::transform([&site](const usgs::SeriesKey& k) {
        return series_row(site, k);
      }));
}

UsgsSeriesMenu::UsgsSeriesMenu(usgs::SiteSeries site,
                               std::vector<UsgsSeriesRow> rows,
                               std::optional<std::size_t> chosen)
    : site_{std::move(site)}, rows_{std::move(rows)}, chosen_{chosen} {}

UsgsSeriesMenu UsgsSeriesMenu::adopt(
    usgs::SiteSeries site, const std::optional<usgs::ByParameter>& keep) {
  std::vector<UsgsSeriesRow> rows = usgs_series_rows(site);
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
