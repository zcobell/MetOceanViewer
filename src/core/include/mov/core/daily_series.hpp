// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/detail/core_key.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

/// The values of a station's local calendar days, one per day, each a
/// statistic (mean, minimum, maximum, ...) of that day (decision 34). A day
/// is not an instant, so this is not a TimeSeries, and no time-zone
/// conversion ever applies to it. Days are strictly increasing. A plain
/// value; there is no default one (a statistic has none).
class DailySeries {
 public:
  /// LengthMismatch if the sizes differ, then the first TimeNotIncreasing
  /// (the index of the first day not after its predecessor).
  [[nodiscard]] static std::expected<DailySeries, ConstructionError> make(
      SeriesMeta meta, std::vector<std::chrono::local_days> days,
      std::vector<Sample> samples, usgs::StatisticId statistic);

  [[nodiscard]] const SeriesMeta& meta() const& noexcept { return meta_; }
  [[nodiscard]] const SeriesMeta& meta() const&& = delete;
  [[nodiscard]] std::span<const std::chrono::local_days> days()
      const& noexcept {
    return days_;
  }
  [[nodiscard]] std::span<const std::chrono::local_days> days() const&& =
      delete;
  [[nodiscard]] std::span<const Sample> samples() const& noexcept {
    return samples_;
  }
  [[nodiscard]] std::span<const Sample> samples() const&& = delete;
  [[nodiscard]] usgs::StatisticId statistic() const noexcept {
    return statistic_;
  }

  /// Core only (convert): the same days and statistic with `samples` and
  /// `meta`. Precondition: samples.size() == size().
  [[nodiscard]] DailySeries with_values(const detail::CoreKey& /*key*/,
                                        SeriesMeta meta,
                                        std::vector<Sample> samples) && {
    return DailySeries{std::move(meta), std::move(days_), std::move(samples),
                       statistic_};
  }

  [[nodiscard]] std::size_t size() const noexcept { return days_.size(); }
  [[nodiscard]] bool empty() const noexcept { return days_.empty(); }

  friend bool operator==(const DailySeries&, const DailySeries&) = default;

 private:
  // make checked the invariant; asserted in debug builds, as TimeSeries does.
  DailySeries(SeriesMeta meta, std::vector<std::chrono::local_days> days,
              std::vector<Sample> samples, usgs::StatisticId statistic)
      : meta_{std::move(meta)},
        days_{std::move(days)},
        samples_{std::move(samples)},
        statistic_{statistic} {
    assert(days_.size() == samples_.size());
    assert(not detail::first_not_increasing(days_));
  }

  SeriesMeta meta_;
  std::vector<std::chrono::local_days> days_;
  std::vector<Sample> samples_;
  usgs::StatisticId statistic_;
};

/// How a unit conversion applies to a daily statistic.
enum class StatisticScale : std::uint8_t {
  /// A value on the unit's scale (maximum, minimum, mean, mode, median, an
  /// instantaneous value): the whole affine map applies.
  point,
  /// A sum or a standard deviation: the scale applies, an offset does not
  /// (the offset of a sum or a spread is not the offset of the scale).
  spread,
  /// Any other code (a variance, a skewness, a count ...): core does not
  /// know how its value scales, so only the identity applies.
  unknown,
};

namespace detail {

struct StatisticScaleRow {
  usgs::StatisticId statistic;
  StatisticScale scale;
};

inline constexpr std::array<StatisticScaleRow, 8> statistic_scales{{
    {.statistic = usgs::StatisticId::maximum(), .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::minimum(), .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::mean(), .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::mode(), .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::median(), .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::instantaneous(),
     .scale = StatisticScale::point},
    {.statistic = usgs::StatisticId::sum(), .scale = StatisticScale::spread},
    {.statistic = usgs::StatisticId::standard_deviation(),
     .scale = StatisticScale::spread},
}};

}  // namespace detail

[[nodiscard]] constexpr StatisticScale statistic_scale(
    const usgs::StatisticId& statistic) noexcept {
  const auto found = std::ranges::find(detail::statistic_scales, statistic,
                                       &detail::StatisticScaleRow::statistic);
  return found == detail::statistic_scales.end() ? StatisticScale::unknown
                                                 : found->scale;
}

/// Whether the whole affine map applies (a point statistic). io's
/// on_unit_scale(CellMethod) agrees on every code it has a method for.
[[nodiscard]] constexpr bool on_unit_scale(
    const usgs::StatisticId& statistic) noexcept {
  return statistic_scale(statistic) == StatisticScale::point;
}

/// A conversion statistic_scale does not allow: an offset for a spread, or
/// anything but the identity for an unknown statistic.
struct StatisticNotConvertible {
  usgs::StatisticId statistic;
  Unit from;
  Unit to;
  friend bool operator==(const StatisticNotConvertible&,
                         const StatisticNotConvertible&) = default;
};

/// convert's errors for daily values: UnitError's, and
/// StatisticNotConvertible.
using DailyUnitError =
    std::variant<IncompatibleUnits, UnknownUnit, StatisticNotConvertible>;

/// A UnitError as a DailyUnitError (every alternative is one).
[[nodiscard]] inline DailyUnitError widened(const UnitError& e) {
  return std::visit([](const auto& alt) { return DailyUnitError{alt}; }, e);
}

/// The daily values in unit `to`, as convert(TimeSeries, Unit) does for
/// instants (Missing and Dry kept, a result that is not finite Missing),
/// plus StatisticNotConvertible for a map statistic_scale does not allow.
/// The identity (hPa to mb) applies to every statistic.
[[nodiscard]] std::expected<DailySeries, DailyUnitError> convert(
    DailySeries d, const Unit& to);

}  // namespace mov::core
