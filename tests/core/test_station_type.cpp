// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// usgs_site_current (decision 92): a USGS site is current when one of its
// series has no last day or a last day at most 30 days before the catalog
// was generated.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"

namespace {

namespace usgs = mov::core::usgs;
using mov::core::usgs_current_within;
using mov::core::usgs_site_current;
using std::chrono::days;
using std::chrono::sys_days;
using UsgsCaps = mov::core::Capabilities<mov::core::provider::Usgs>;

constexpr sys_days generated = std::chrono::year{2026} / 10 / 15;

/// A gage height series `id` (one character, repeated) whose last value is
/// on `last`; nullopt: ongoing.
usgs::SeriesInfo series(char id, std::optional<sys_days> last) {
  const auto series_id = usgs::TimeSeriesId::make(std::string(32, id));
  const auto parameter = usgs::ParameterCode::make("00065");
  const auto validity = mov::core::ValidRange::make(
      {.first = sys_days{std::chrono::year{2001} / 1 / 1}, .last = last});
  REQUIRE(series_id.has_value());
  REQUIRE(parameter.has_value());
  REQUIRE(validity.has_value());
  return {.id = *series_id,
          .parameter = *parameter,
          .statistic = usgs::StatisticId::instantaneous(),
          .parameter_name = "Gage height",
          .primary = true,
          .unit = std::nullopt,
          .validity = *validity};
}

UsgsCaps site(std::vector<usgs::SeriesInfo> rows) {
  auto set = usgs::SeriesSet::make(std::move(rows));
  REQUIRE(set.has_value());
  return {.series = std::move(set).value_or(usgs::SeriesSet{})};
}

}  // namespace

TEST_CASE("a USGS site is current within 30 days of its last value",
          "[core][station_type]") {
  STATIC_REQUIRE(usgs_current_within == days{30});
  CHECK(usgs_site_current(site({series('a', std::nullopt)}), generated));
  CHECK(usgs_site_current(site({series('a', generated)}), generated));
  CHECK(
      usgs_site_current(site({series('a', generated - days{30})}), generated));
  CHECK(not usgs_site_current(site({series('a', generated - days{31})}),
                              generated));
  // One current series is enough.
  CHECK(usgs_site_current(site({series('a', generated - days{3000}),
                                series('b', generated - days{1})}),
                          generated));
  CHECK(not usgs_site_current(site({}), generated));
}
