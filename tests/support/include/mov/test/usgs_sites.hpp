// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// USGS sites' series as the selection's fetch hands them over
// (core::usgs::SiteSeries), for the Query tests of view and app.
// Header-only; the test links core (through view or app).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"

namespace mov::test::usgs {

namespace cu = core::usgs;

[[nodiscard]] inline cu::ParameterCode parameter(std::string_view code) {
  const auto p = cu::ParameterCode::make(code);
  REQUIRE(p.has_value());
  return *p;
}

[[nodiscard]] inline cu::Sublocation sublocation(std::string_view text) {
  auto s = cu::Sublocation::make(std::string{text});
  REQUIRE(s.has_value());
  return *std::move(s);
}

/// One series of a site: `id` repeated to the 32 hex digits of an id,
/// Primary, named "name of <code>" unless `name` is given.
struct Series {
  char id;
  std::string_view code;
  cu::StatisticId statistic = cu::StatisticId::instantaneous();
  std::optional<std::string_view> where = std::nullopt;
  std::string_view description = "";
  std::optional<std::string_view> name = std::nullopt;
  std::optional<core::Unit> unit = std::nullopt;
  /// The day of the last value; nullopt: ongoing.
  std::optional<std::chrono::sys_days> last = std::nullopt;
};

[[nodiscard]] inline cu::SeriesInfo info(const Series& s) {
  const auto id = cu::TimeSeriesId::make(std::string(32, s.id));
  REQUIRE(id.has_value());
  return {.id = *id,
          .parameter = parameter(s.code),
          .statistic = s.statistic,
          .parameter_name =
              s.name ? std::string{*s.name} : "name of " + std::string{s.code},
          .primary = true,
          .unit = s.unit,
          .validity =
              *core::ValidRange::make({.first = std::nullopt, .last = s.last}),
          .sublocation = s.where.transform(sublocation),
          .description = std::string{s.description}};
}

/// The site's series.
[[nodiscard]] inline cu::SiteSeries site(const std::vector<Series>& series) {
  std::vector<cu::SeriesInfo> rows;
  for (const Series& s : series) {
    rows.push_back(info(s));
  }
  auto set = cu::SeriesSet::make(std::move(rows));
  REQUIRE(set.has_value());
  return cu::SiteSeries{std::move(set).value_or(cu::SeriesSet{})};
}

/// Continuous values of `code`, at `where` if given.
[[nodiscard]] inline cu::ByParameter by(
    std::string_view code, std::optional<std::string_view> where = {}) {
  return {.parameter = parameter(code),
          .sublocation = where.transform(sublocation)};
}

[[nodiscard]] inline core::StationId<core::provider::Usgs> site_id(
    std::string_view id) {
  auto s = core::StationId<core::provider::Usgs>::make(std::string{id});
  REQUIRE(s.has_value());
  return *std::move(s);
}

}  // namespace mov::test::usgs
