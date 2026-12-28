// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/skill.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "clamp_nan.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/finite.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

namespace {

using std::chrono::milliseconds;

bool is_one_of(const QuantityId& q,
               std::span<const Quantity> quantities) noexcept {
  const Quantity* registry = std::get_if<Quantity>(&q);
  return registry != nullptr and std::ranges::contains(quantities, *registry);
}

// By quantity, and by unit for the generic quantities of a file.
bool is_direction(const SeriesMeta& meta) {
  constexpr std::array directions{Quantity::wind_direction,
                                  Quantity::wave_direction};
  return is_one_of(meta.quantity(), directions) or meta.unit() == degree();
}

std::optional<ComparisonErrc> datum_fault(const SeriesMeta& observed,
                                          const SeriesMeta& modeled) {
  if (not datum_applicable(observed.quantity())) {
    return std::nullopt;
  }
  const std::optional<VerticalDatum> d_o = observed.datum();
  const std::optional<VerticalDatum> d_m = modeled.datum();
  if (not d_o) {
    return ComparisonErrc::observed_datum_unknown;
  }
  if (not d_m) {
    return ComparisonErrc::modeled_datum_unknown;
  }
  if (not comparable_across_stations(*d_o) or
      not comparable_across_stations(*d_m)) {
    return ComparisonErrc::station_zero;
  }
  return *d_o == *d_m ? std::nullopt
                      : std::optional{ComparisonErrc::datums_differ};
}

// b - a for a <= b; two times of a series can be farther apart than
// milliseconds count, and then it is their largest value.
milliseconds elapsed(Time a, Time b) noexcept {
  const auto unsigned_ms = [](Time t) {
    return static_cast<std::uint64_t>(t.time_since_epoch().count());
  };
  constexpr auto most =
      static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  return milliseconds{static_cast<std::int64_t>(
      std::min(unsigned_ms(b) - unsigned_ms(a), most))};
}

}  // namespace

// ---- the pair ----

std::expected<ObsVsModel, ComparisonErrc> ObsVsModel::make(Series s) {
  const SeriesMeta& o = s.observed.meta();
  const SeriesMeta& m = s.modeled.meta();
  if (token(o.quantity()) != token(m.quantity())) {
    return std::unexpected{ComparisonErrc::quantities_differ};
  }
  if (is_direction(o) or is_direction(m)) {
    return std::unexpected{ComparisonErrc::direction};
  }
  if (not o.unit()) {
    return std::unexpected{ComparisonErrc::observed_unit_unknown};
  }
  if (not m.unit()) {
    return std::unexpected{ComparisonErrc::modeled_unit_unknown};
  }
  Unit unit = *o.unit();
  if (not conversion(*m.unit(), unit)) {
    return std::unexpected{ComparisonErrc::units_incompatible};
  }
  if (const auto fault = datum_fault(o, m)) {
    return std::unexpected{*fault};
  }
  return convert(std::move(s.modeled), unit)
      .transform([&](TimeSeries modeled) {
        return ObsVsModel{std::move(s.observed), std::move(modeled),
                          std::move(unit)};
      })
      .transform_error([](const UnitError&) {  // ruled out above
        return ComparisonErrc::units_incompatible;
      });
}

std::optional<TimeRange> time_compared(const ObsVsModel& pair,
                                       const TimeRange& asked) {
  const std::span<const Time> run = pair.modeled().times();
  if (run.empty()) {
    return std::nullopt;
  }
  const Time begin = std::max(asked.begin(), run.front());
  // Half-open, so the last sample needs a millisecond more. There is one:
  // the last sample is before asked.end().
  const Time end =
      run.back() < asked.end() ? run.back() + milliseconds{1} : asked.end();
  const auto range = TimeRange::make(begin, end);
  return range ? std::optional{*range} : std::nullopt;
}

namespace {

// The samples of one series in the time compared.
struct Track {
  std::span<const Time> times;
  std::span<const Sample> samples;
  TimeRange compared;

  [[nodiscard]] std::size_t size() const noexcept { return times.size(); }
};

Track track_of(const TimeSeries& s, const TimeRange& compared) {
  const Window w = index_window(s.times(), compared);
  return {.times = s.times().subspan(w.lo, w.hi - w.lo),
          .samples = s.samples().subspan(w.lo, w.hi - w.lo),
          .compared = compared};
}

auto positions(const Track& track) {
  return std::views::iota(std::size_t{0}, track.size());
}

// ---- matching ----

// The two values the model is interpolated between at a time; at one of its
// own times, that value twice.
struct Bracket {
  Extreme before;
  Extreme after;

  [[nodiscard]] milliseconds step() const noexcept {
    return elapsed(before.time, after.time);
  }
  // before.time <= t <= after.time, at most longest_filled_step apart.
  [[nodiscard]] double at(Time t) const noexcept {
    if (before.time == after.time) {
      return before.value;
    }
    const auto part = static_cast<double>((t - before.time).count());
    const auto whole = static_cast<double>(step().count());
    return std::lerp(before.value, after.value, part / whole);
  }
};

std::optional<Extreme> value_at(const TimeSeries& s, std::size_t i) {
  return s.samples()[i].value().transform(
      [&](double v) { return Extreme{.value = v, .time = s.times()[i]}; });
}

std::optional<Bracket> bracket(const TimeSeries& model, Time t) {
  const std::span<const Time> times = model.times();
  const auto at = static_cast<std::size_t>(std::ranges::lower_bound(times, t) -
                                           times.begin());
  if (at == times.size()) {
    return std::nullopt;
  }
  const bool equal_time = times[at] == t;
  if (at == 0 and not equal_time) {
    return std::nullopt;
  }
  const auto before = value_at(model, equal_time ? at : at - 1);
  const auto after = value_at(model, at);
  if (not before or not after) {
    return std::nullopt;
  }
  return Bracket{.before = *before, .after = *after};
}

}  // namespace

std::expected<Matched, MatchError> matched(const ObsVsModel& pair,
                                           const TimeRange& compared) {
  const Track observed = track_of(pair.observed(), compared);
  const auto bracket_of = [&](std::size_t i) {
    return observed.samples[i].is_value()
               ? bracket(pair.modeled(), observed.times[i])
               : std::nullopt;
  };
  std::vector<MatchedValue> values = filter_map(
      positions(observed), [&](std::size_t i) -> std::optional<MatchedValue> {
        const auto around = bracket_of(i);
        const auto value = observed.samples[i].value();
        if (not value or not around or around->step() > longest_filled_step) {
          return std::nullopt;
        }
        return MatchedValue{.time = observed.times[i],
                            .observed = *value,
                            .modeled = around->at(observed.times[i])};
      });
  if (values.size() >= 2) {
    return Matched{std::move(values), pair.observed().meta().quantity(),
                   pair.unit()};
  }
  const std::vector<milliseconds> too_long =
      filter_map(positions(observed), [&](std::size_t i) {
        return bracket_of(i)
            .transform(&Bracket::step)
            .and_then([](milliseconds step) {
              return step > longest_filled_step ? std::optional{step}
                                                : std::nullopt;
            });
      });
  if (too_long.empty()) {
    return std::unexpected{MatchError{TooFewTimes{.matched = values.size()}}};
  }
  return std::unexpected{
      MatchError{StepTooLong{.step = std::ranges::min(too_long)}}};
}

// ---- measures ----

namespace {

PairMoments moments_of(std::span<const MatchedValue> values) noexcept {
  // An ordered fold, as wet_moments: the join is associative only up to
  // rounding.
  const auto each = values | std::views::transform([](const MatchedValue& v) {
                      return PairMoments::of({.x = v.observed, .y = v.modeled});
                    });
  return std::accumulate(each.begin(), each.end(), PairMoments{}, std::plus{});
}

// 1 - part / whole; nullopt when `whole` is 0, or so small that the quotient
// overflows.
std::optional<double> one_minus_ratio(double part, double whole) noexcept {
  if (whole <= 0.0) {
    return std::nullopt;
  }
  const double measure = 1.0 - (part / whole);
  return is_finite(measure) ? std::optional{measure} : std::nullopt;
}

// Willmott's denominator needs the observed mean, hence a second pass.
double potential_error(std::span<const MatchedValue> values,
                       double observed_mean) noexcept {
  const auto each =
      values | std::views::transform([observed_mean](const MatchedValue& v) {
        const double reach = std::abs(v.modeled - observed_mean) +
                             std::abs(v.observed - observed_mean);
        return reach * reach;
      });
  return std::accumulate(each.begin(), each.end(), 0.0);
}

// sum(e^2) is at most the denominator; the clamp absorbs rounding.
std::optional<double> willmott(double squared_error,
                               double potential) noexcept {
  return one_minus_ratio(squared_error, potential).transform([](double d) {
    return detail::at_least(d, 0.0);
  });
}

std::optional<double> scatter_index(const QuantityId& quantity, double rmse,
                                    double observed_mean) noexcept {
  constexpr std::array magnitudes{
      Quantity::wave_height, Quantity::wave_period_dominant,
      Quantity::wave_period_average, Quantity::wind_speed, Quantity::wind_gust};
  if (not is_one_of(quantity, magnitudes) or observed_mean <= 0.0) {
    return std::nullopt;
  }
  const double index = rmse / observed_mean;
  return is_finite(index) ? std::optional{index} : std::nullopt;
}

}  // namespace

std::expected<Skill, NonFiniteMoments> skill(const Matched& m) {
  const PairMoments moments = moments_of(m.values());
  const auto n = static_cast<double>(moments.n());
  // sum(e^2), from two terms that are not negative.
  const double squared_error =
      moments.m2e() + (n * moments.mean_e() * moments.mean_e());
  const double potential = potential_error(m.values(), moments.mean_x());
  if (not moments_finite(moments) or not is_finite(squared_error) or
      not is_finite(potential)) {
    return std::unexpected{NonFiniteMoments{}};
  }
  const double rmse = std::sqrt(squared_error / n);
  return Skill{
      .unit = m.unit(),
      .bias = moments.mean_e(),
      .rmse = rmse,
      .r_squared = correlation_squared(moments),
      .willmott = willmott(squared_error, potential),
      .nash_sutcliffe = one_minus_ratio(squared_error, moments.m2x()),
      .scatter_index = scatter_index(m.quantity(), rmse, moments.mean_x())};
}

// ---- peaks ----

namespace {

// What stands beside a cut between two samples: the nearest values, and
// whether a Dry sample lies between them.
struct Stretch {
  Gap ends;
  bool dry;
};

// `cut` in [0, size()]: before the sample of that index.
Stretch stretch_at(const Track& track, std::size_t cut) {
  const auto left = track.samples.first(cut) | std::views::reverse;
  const auto right = track.samples.subspan(cut);
  const auto before = std::ranges::find_if(left, &Sample::is_value);
  const auto after = std::ranges::find_if(right, &Sample::is_value);
  const auto steps_left = static_cast<std::size_t>(before - left.begin());
  const auto steps_right = static_cast<std::size_t>(after - right.begin());
  return {.ends = {.last_before =
                       before == left.end()
                           ? std::nullopt
                           : std::optional{track.times[cut - 1 - steps_left]},
                   .first_after =
                       after == right.end()
                           ? std::nullopt
                           : std::optional{track.times[cut + steps_right]}},
          .dry = std::any_of(left.begin(), before,
                             [](const Sample& s) { return s.is_dry(); }) or
                 std::any_of(right.begin(), after,
                             [](const Sample& s) { return s.is_dry(); })};
}

milliseconds length(const Track& track, const Gap& ends) noexcept {
  return elapsed(ends.last_before.value_or(track.compared.begin()),
                 ends.first_after.value_or(track.compared.end()));
}

// The stretches that hold or touch `t`: the one before and the one after a
// value at t, else the one t lies in, twice.
std::array<Stretch, 2> stretches_around(const Track& track, Time t) {
  const auto cut = static_cast<std::size_t>(
      std::ranges::lower_bound(track.times, t) - track.times.begin());
  const bool on_value = cut < track.size() and track.times[cut] == t and
                        track.samples[cut].is_value();
  return {stretch_at(track, cut), stretch_at(track, on_value ? cut + 1 : cut)};
}

template <class Counts>
std::optional<Gap> stretch_around(const Track& track, Time t, Counts counts) {
  const std::array around = stretches_around(track, t);
  const auto found = std::ranges::find_if(around, counts);
  return found == around.end() ? std::nullopt : std::optional{found->ends};
}

// The gap that holds or touches `t`.
std::optional<Gap> gap_at(const Track& track, Time t) {
  return stretch_around(track, t, [&track](const Stretch& s) {
    return s.dry or length(track, s.ends) > longest_filled_step;
  });
}

// The end of the time compared beside `t`, with no value between.
std::optional<Gap> end_at(const Track& track, Time t) {
  return stretch_around(track, t, [](const Stretch& s) {
    return not s.ends.last_before or not s.ends.first_after;
  });
}

// How far apart the values stand at `t`, the time of one of them.
milliseconds spacing_at(const Track& track, Time t) {
  const std::array around = stretches_around(track, t);
  return std::max(length(track, around[0].ends), length(track, around[1].ends));
}

Extreme peak_of(const ValueSummary& s, const QuantityId& quantity) noexcept {
  constexpr std::array lowest{Quantity::air_pressure};
  return is_one_of(quantity, lowest) ? s.min() : s.max();
}

// The first gap `find` gives for the times at which `track` has the value of
// its peak: on a plateau the first time and the last count alike. (A loop:
// `find` runs once a time, and stops at the first gap.)
template <class Find>
std::optional<Gap> gap_at_peak(const Track& track, const Extreme& peak,
                               Find find) {
  for (const std::size_t i : positions(track)) {
    if (track.samples[i].value() != std::optional{peak.value}) {
      continue;
    }
    if (const std::optional<Gap> gap = find(track.times[i])) {
      return gap;
    }
  }
  return std::nullopt;
}

// The samples at most peak_reach from `t`, a time in the time compared. The
// ends of that are compared with, never added to past it, so no sum
// overflows.
Track near(const TimeSeries& model, const TimeRange& compared, Time t) {
  const Time begin = elapsed(compared.begin(), t) <= peak_reach
                         ? compared.begin()
                         : t - peak_reach;
  const Time end = elapsed(t, compared.end()) <= peak_reach
                       ? compared.end()
                       : t + peak_reach + milliseconds{1};
  return track_of(model, TimeRange::make(begin, end).value_or(compared));
}

std::optional<ValueSummary> summary(const Track& track) {
  return summarize(track.times, track.samples).summary();
}

PeakResult peaks_within(const ObsVsModel& pair, const TimeRange& compared) {
  const Track observed = track_of(pair.observed(), compared);
  const Track modeled = track_of(pair.modeled(), compared);
  const auto peak = [&pair](const ValueSummary& s) {
    return peak_of(s, pair.observed().meta().quantity());
  };
  const auto observed_peak = summary(observed).transform(peak);
  const auto run_peak = summary(modeled).transform(peak);
  if (not observed_peak) {
    return PeakWithheld{NotObserved{.gap = {}, .modeled = run_peak}};
  }
  if (not run_peak) {
    return PeakWithheld{NotModeled{.gap = {}, .observed = *observed_peak}};
  }

  // The model's highest value goes first: its gap is the one in the storm.
  const auto gap_of = [](const Track& track) {
    return [&track](Time t) { return gap_at(track, t); };
  };
  const auto unobserved =
      gap_at_peak(modeled, *run_peak, gap_of(observed))
          .or_else([&] {
            return gap_at_peak(observed, *observed_peak, gap_of(observed));
          })
          .or_else([&] {
            return gap_at_peak(observed, *observed_peak,
                               [&](Time t) { return end_at(observed, t); });
          });
  if (unobserved) {
    return PeakWithheld{NotObserved{.gap = *unobserved, .modeled = run_peak}};
  }
  if (const auto gap = gap_at(modeled, observed_peak->time)) {
    return PeakWithheld{NotModeled{.gap = *gap, .observed = *observed_peak}};
  }

  // Outside every gap of the model, so it has a value within reach.
  const Track reach = near(pair.modeled(), compared, observed_peak->time);
  const auto nearby = summary(reach);
  if (not nearby) {
    return PeakWithheld{NotModeled{.gap = {}, .observed = *observed_peak}};
  }
  const Extreme modeled_peak = peak(*nearby);
  if (const auto gap = gap_at_peak(reach, modeled_peak, gap_of(modeled))) {
    return PeakWithheld{NotModeled{.gap = *gap, .observed = *observed_peak}};
  }
  if (nearby->first().value == modeled_peak.value or
      nearby->last().value == modeled_peak.value) {
    return PeakWithheld{
        NoPeakNearby{.observed = *observed_peak, .modeled = *run_peak}};
  }
  return PeakDifference{
      .observed = *observed_peak,
      .modeled = modeled_peak,
      .step = std::max(spacing_at(observed, observed_peak->time),
                       spacing_at(modeled, modeled_peak.time)),
      .beyond_reach =
          run_peak->value == modeled_peak.value ? std::nullopt : run_peak};
}

}  // namespace

PeakResult peaks(const ObsVsModel& pair, const TimeRange& asked) {
  // At another time than the run's nothing is modeled; what was observed in
  // `asked` still says which peak that is about.
  return peaks_within(pair, time_compared(pair, asked).value_or(asked));
}

}  // namespace mov::core
