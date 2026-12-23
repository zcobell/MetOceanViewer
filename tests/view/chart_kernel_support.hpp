// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <catch2/catch_tostring.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"

// Seeded inputs for the chart kernel's tests and benchmark
// (test_min_max_index.cpp, test_column_grid*.cpp, bench_chart_kernel.cpp),
// and a Catch2 string for TimeRange.

namespace mov::test::view {

/// SplitMix64: fully specified, so a seed gives the same inputs with every
/// standard library (the std distributions do not).
class SplitMix {
 public:
  explicit constexpr SplitMix(std::uint64_t seed) noexcept : state_{seed} {}

  constexpr std::uint64_t next() noexcept {
    state_ += 0x9E37'79B9'7F4A'7C15U;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xBF58'476D'1CE4'E5B9U;
    z = (z ^ (z >> 27U)) * 0x94D0'49BB'1331'11EBU;
    return z ^ (z >> 31U);
  }

  /// Uniform in [0, n) for n >= 1 (the modulo bias is immaterial here).
  constexpr std::uint64_t below(std::uint64_t n) noexcept { return next() % n; }

  /// Uniform in [lo, hi], lo <= hi, over the whole int64 range.
  constexpr std::int64_t between(std::int64_t lo, std::int64_t hi) noexcept {
    const std::uint64_t width =
        static_cast<std::uint64_t>(hi) - static_cast<std::uint64_t>(lo);
    const std::uint64_t offset =
        width == ~std::uint64_t{0} ? next() : below(width + 1);
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(lo) + offset);
  }

 private:
  std::uint64_t state_;
};

/// A series' value samples packed as PlotSeries packs them: their times and
/// their values, in order.
struct Packed {
  std::vector<core::Time> times;
  std::vector<double> values;
};

[[nodiscard]] inline Packed packed(const core::TimeSeries& s) {
  Packed out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (const std::optional<double> v = s.samples()[i].value()) {
      out.times.push_back(s.times()[i]);
      out.values.push_back(*v);
    }
  }
  return out;
}

/// What a seeded series looks like.
struct SeriesShape {
  std::size_t size;
  /// Values are 0 to levels - 1, so a small count makes ties common.
  std::uint64_t levels;
  /// Out of 1000 samples, how many are Missing and how many Dry.
  std::uint64_t missing_per_mille;
  std::uint64_t dry_per_mille;
  /// Steps are 1 to max_step ms, and one in 64 is 50 times longer.
  std::int64_t max_step;
  std::int64_t start_ms;
};

/// A seeded series of that shape.
[[nodiscard]] inline core::TimeSeries seeded_series(std::uint64_t seed,
                                                    const SeriesShape& shape) {
  SplitMix rng{seed};
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  times.reserve(shape.size);
  samples.reserve(shape.size);
  std::int64_t t = shape.start_ms;
  for (std::size_t i = 0; i < shape.size; ++i) {
    times.push_back(core::Time{std::chrono::milliseconds{t}});
    const std::uint64_t roll = rng.below(1000);
    if (roll < shape.missing_per_mille) {
      samples.emplace_back(core::Missing{});
    } else if (roll < shape.missing_per_mille + shape.dry_per_mille) {
      samples.emplace_back(core::Dry{});
    } else {
      samples.push_back(core::finite_or_missing(
          static_cast<double>(rng.below(shape.levels))));
    }
    const auto step = 1 + static_cast<std::int64_t>(rng.below(
                              static_cast<std::uint64_t>(shape.max_step)));
    t += rng.below(64) == 0 ? 50 * step : step;
  }
  return *core::TimeSeries::make(std::move(times), std::move(samples),
                                 core::SeriesMeta{});
}

}  // namespace mov::test::view

// TimeRange has begin() and end(), so Catch2 mistakes it for a range of
// iterators and fails to compile its stringification (as in
// tests/core/test_helpers.hpp).
template <>
struct Catch::StringMaker<mov::core::TimeRange> {
  static std::string convert(const mov::core::TimeRange& range) {
    return "[" + std::to_string(range.begin().time_since_epoch().count()) +
           ", " + std::to_string(range.end().time_since_epoch().count()) +
           ") ms";
  }
};
