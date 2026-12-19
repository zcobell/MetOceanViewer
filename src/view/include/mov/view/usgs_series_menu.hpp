// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/view/edit_effect.hpp"

/// The Query tab's USGS series menu (docs/gui-design.md sections 4.3 and
/// 4.7): the site's continuous series, known only once the selection's
/// fetch has the site's metadata (the app's Query::adopt).
namespace mov::view {

/// One row of the series menu: one logical series of the site (decision
/// 37), continuous values of a parameter at a sublocation.
struct UsgsSeriesRow {
  core::usgs::ByParameter series;
  /// USGS's parameter name ("Gage height, ft"), from the series' latest
  /// epoch. Text from outside: shown as plain text.
  std::string label;
  /// The sublocation and USGS's web description, " · " between them;
  /// empty when the series has neither.
  std::string detail;
  friend bool operator==(const UsgsSeriesRow&, const UsgsSeriesRow&) = default;
};

/// The rows of the site's continuous logical series (statistic 00011):
/// those of core::usgs::default_parameter_order first, in its order, then
/// the others in parameter-code order; each parameter's sublocations in
/// key order (the main sensor first). Daily series have no row: the Query
/// tab asks continuous values only (decision 34).
[[nodiscard]] std::vector<UsgsSeriesRow> usgs_series_rows(
    const core::usgs::SiteSeries& site);

/// A USGS site's series once they are known: the site's series, their
/// menu, and the chosen row, if any. Nothing is chosen when there is
/// nothing to ask (core::usgs::default_series gives no row: the site has
/// none of the map's parameters now), until the user chooses a row.
/// Invariant: a chosen row is one of the menu's. A moved-from menu is
/// valid but unspecified: only assign to it or destroy it.
class UsgsSeriesMenu {
 public:
  /// The menu of `site` with `keep` chosen where the menu has it (the
  /// user's series, when the site's series are fetched again), else
  /// core::usgs::default_series's (the series the fetch asks first).
  [[nodiscard]] static UsgsSeriesMenu adopt(
      core::usgs::SiteSeries site,
      const std::optional<core::usgs::ByParameter>& keep);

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
