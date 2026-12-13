// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/daily_series.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <utility>
#include <vector>

#include "core_access.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/units.hpp"
#include "series_rebuild.hpp"

namespace mov::core {

std::expected<DailySeries, ConstructionError> DailySeries::make(
    SeriesMeta meta, std::vector<std::chrono::local_days> days,
    std::vector<Sample> samples, usgs::StatisticId statistic) {
  if (days.size() != samples.size()) {
    return std::unexpected{ConstructionError{
        LengthMismatch{.times = days.size(), .samples = samples.size()}}};
  }
  if (const auto bad = detail::first_not_increasing(days)) {
    return std::unexpected{ConstructionError{TimeNotIncreasing{.index = *bad}}};
  }
  return DailySeries{std::move(meta), std::move(days), std::move(samples),
                     statistic};
}

namespace {

/// Whether `map` may convert a statistic of this scale.
bool applies(const Affine& map, StatisticScale scale) noexcept {
  switch (scale) {
    case StatisticScale::point:
      return true;
    case StatisticScale::spread:
      return map.offset == 0.0;
    case StatisticScale::unknown:
      break;
  }
  return map == Affine{};
}

}  // namespace

std::expected<DailySeries, DailyUnitError> convert(DailySeries d,
                                                   const Unit& to) {
  const std::optional<Unit>& from = d.meta().unit();
  if (not from) {
    return std::unexpected{DailyUnitError{UnknownUnit{}}};
  }
  const auto map = conversion(*from, to);
  if (not map) {
    return std::unexpected{DailyUnitError{map.error()}};
  }
  if (not applies(*map, statistic_scale(d.statistic()))) {
    return std::unexpected{DailyUnitError{StatisticNotConvertible{
        .statistic = d.statistic(), .from = *from, .to = to}}};
  }
  // The identity (hPa to mb, say) renames the unit and keeps the samples
  // as they are, as convert(TimeSeries) does.
  std::vector<Sample> samples(d.samples().begin(), d.samples().end());
  if (not(*map == Affine{})) {
    std::ranges::transform(
        samples, samples.begin(),
        [&a = *map](Sample x) noexcept { return detail::apply_affine(a, x); });
  }
  const detail::CoreKey key = detail::CoreAccess::key();
  SeriesMeta meta = d.meta().rewrite_unit(key, to);
  return std::move(d).with_values(key, std::move(meta), std::move(samples));
}

}  // namespace mov::core
