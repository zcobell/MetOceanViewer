// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "scenario.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_display.hpp"

namespace mov::bench {
namespace {

using namespace std::chrono_literals;

constexpr core::Time year_start{
    std::chrono::sys_days{std::chrono::year{2025} / 1 / 1}};

// Uniform in [-1, 1) from mt19937, whose output the standard fixes (the
// standard's distributions are implementation-defined).
[[nodiscard]] double uniform(std::mt19937& engine) {
  constexpr double scale = 0x1p-31;
  return static_cast<double>(engine()) * scale - 1.0;
}

// Where samples are missing: bursts starting at random, about one per
// `period` samples, each 1 to 2 x mean_length samples long, from their own
// engine so the values do not depend on them. Some 200 outages and 1 % of
// the samples over a year at 1-minute data.
class Outages {
 public:
  Outages(std::size_t index, std::size_t points)
      : engine_{1'000U + static_cast<std::uint32_t>(index)},
        period_{std::max<std::size_t>(1, points / bursts_in(points))},
        mean_length_{
            std::max<std::size_t>(1, points / 100 / bursts_in(points))} {}

  // Whether sample i (asked in order) is missing.
  [[nodiscard]] bool missing(std::size_t i) {
    if (i < end_) {
      return true;
    }
    if (engine_() % period_ == 0) {
      end_ = i + 1 + engine_() % (2 * mean_length_);
      return true;
    }
    return false;
  }

 private:
  // 200 in a year of minutes; at least one.
  [[nodiscard]] static std::size_t bursts_in(std::size_t points) {
    return std::max<std::size_t>(1, points / 2'628);
  }

  std::mt19937 engine_;
  std::size_t period_;
  std::size_t mean_length_;
  std::size_t end_ = 0;
};

// Whether a sample `since` the start falls into a gap that repeats.
[[nodiscard]] bool in_regular_gap(Gaps gaps, std::chrono::minutes since) {
  if (gaps == Gaps::six_hourly) {
    return since % 6h >= 5h + 30min;
  }
  if (gaps == Gaps::daily) {
    // 367 is prime and more than a year's days: every length differs.
    const auto day = since / std::chrono::days{1};
    const std::chrono::minutes length = 8h + ((day * 151 % 367) * 1min);
    return since % std::chrono::days{1} >= 24h - length;
  }
  return false;
}

// The part a series has in the chart: one station's of several, or one of the
// gauge's three.
[[nodiscard]] view::SeriesRole role_of(Content content, std::size_t index) {
  switch (content) {
    case Content::observed:
      return view::SeriesRole::observed;
    case Content::predicted:
      return view::SeriesRole::predicted;
    case Content::run:
      return view::SeriesRole::other;
    case Content::gauge:
      return index == 0   ? view::SeriesRole::observed
             : index == 1 ? view::SeriesRole::predicted
                          : view::SeriesRole::residual;
  }
  std::unreachable();
}

[[nodiscard]] core::Quantity quantity_of(view::SeriesRole role) {
  return role == view::SeriesRole::predicted
             ? core::Quantity::water_level_prediction
         : role == view::SeriesRole::residual ? core::Quantity::difference
                                              : core::Quantity::water_level;
}

}  // namespace

view::ShownSeries make_series(const Scenario& scenario, std::size_t index) {
  constexpr double two_pi = 2.0 * std::numbers::pi;
  const view::SeriesRole role = role_of(scenario.content, index);
  // A gauge's three series are of one station, so of one weather.
  const std::size_t station = scenario.content == Content::gauge ? 0 : index;
  const auto k = static_cast<double>(station);
  std::mt19937 engine{42U + static_cast<std::uint32_t>(station)};
  Outages outages{index, scenario.samples};
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  times.reserve(scenario.samples);
  samples.reserve(scenario.samples);
  double surge = 0.0;
  for (std::size_t i = 0; i < scenario.samples; ++i) {
    const std::chrono::minutes since =
        scenario.step * static_cast<std::int64_t>(i);
    const double hours =
        std::chrono::duration<double, std::ratio<3600>>{since}.count();
    surge = 0.999 * surge + 0.006 * uniform(engine);
    const double weather = surge + 0.03 * uniform(engine);
    const double tide = 0.45 * std::sin(two_pi * hours / 12.42 + 0.3 * k) +
                        0.18 * std::sin(two_pi * hours / 23.93) +
                        0.1 * std::sin(two_pi * hours / (24.0 * 14.77));
    const double level =
        role == view::SeriesRole::residual
            ? weather
            : tide + 0.05 * k +
                  (role == view::SeriesRole::observed ? weather : 0.0);
    const bool out = (scenario.gaps == Gaps::outages and outages.missing(i)) or
                     in_regular_gap(scenario.gaps, since);
    const bool dry = scenario.gaps == Gaps::alternate and i % 2 == 1;
    times.push_back(year_start + since);
    samples.push_back(dry   ? core::Sample{core::Dry{}}
                      : out ? core::Sample{core::Missing{}}
                            : core::finite_or_missing(level));
  }
  const auto meta = core::SeriesMeta::make({.quantity = quantity_of(role),
                                            .label = {},
                                            .unit = core::LengthUnit::meter});
  // Stations without a datum have an axis each; a residual can have none.
  auto series = core::TimeSeries::make(
      std::move(times), std::move(samples),
      meta.assume_datum(core::VerticalDatum::mllw).value_or(meta));
  assert(series.has_value());  // as many increasing times as samples
  return view::ShownSeries::make(*std::move(series), role, 0);
}

WindowShare tour_window(double phase) {
  constexpr double deepest_zoom = 120.0;
  const double t = std::clamp(phase, 0.0, 1.0);
  const double width = std::min(
      1.0, std::exp(-std::log(deepest_zoom) * std::sin(std::numbers::pi * t)));
  const double center = 0.5 + 0.3 * std::sin(2.0 * std::numbers::pi * t);
  return {.begin = std::clamp(center - width / 2.0, 0.0, 1.0 - width),
          .width = width};
}

WindowShare pan_window(double frames, double width) {
  constexpr double share_a_frame = 0.004;
  const double room = 1.0 - width;
  if (not(room > 0.0)) {
    return {.begin = 0.0, .width = 1.0};
  }
  return {
      .begin = std::min(
          there_and_back(std::max(frames, 0.0) * share_a_frame * width, room),
          room),
      .width = width};
}

WindowShare window_at(const Scenario& scenario, double position,
                      double length) {
  if (not scenario.pan) {
    return tour_window(std::fmod(position / length, 1.0));
  }
  // Panning needs a window smaller than the span.
  constexpr double most = 0.98;
  const std::chrono::duration<double> span =
      scenario.step * static_cast<std::int64_t>(scenario.samples);
  return pan_window(position, std::min(most, *scenario.pan / span));
}

}  // namespace mov::bench
