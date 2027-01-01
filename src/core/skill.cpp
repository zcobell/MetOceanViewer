// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/skill.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "core_access.hpp"
#include "difference_label.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/detail/numeric.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/finite.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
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
  if (not comparable_across_stations(*d_o)) {
    return ComparisonErrc::observed_station_zero;
  }
  if (not comparable_across_stations(*d_m)) {
    return ComparisonErrc::modeled_station_zero;
  }
  return *d_o == *d_m ? std::nullopt
                      : std::optional{ComparisonErrc::datums_differ};
}

// A quantity is compared with itself, and a modeled water level with the
// predicted tide too: that is a water level, without the weather.
bool same_kind(const QuantityId& observed, const QuantityId& modeled) {
  return token(observed) == token(modeled) or
         (observed == QuantityId{Quantity::water_level_prediction} and
          modeled == QuantityId{Quantity::water_level});
}

}  // namespace

// ---- the pair ----

std::expected<void, ComparisonErrc> comparable(const SeriesMeta& observed,
                                               const SeriesMeta& modeled) {
  if (not same_kind(observed.quantity(), modeled.quantity())) {
    return std::unexpected{ComparisonErrc::quantities_differ};
  }
  if (is_direction(observed) or is_direction(modeled)) {
    return std::unexpected{ComparisonErrc::direction};
  }
  if (not observed.unit()) {
    return std::unexpected{ComparisonErrc::observed_unit_unknown};
  }
  if (not modeled.unit()) {
    return std::unexpected{ComparisonErrc::modeled_unit_unknown};
  }
  if (not conversion(*modeled.unit(), *observed.unit())) {
    return std::unexpected{ComparisonErrc::units_incompatible};
  }
  if (const auto fault = datum_fault(observed, modeled)) {
    return std::unexpected{*fault};
  }
  return {};
}

std::expected<ObsVsModel, ComparisonErrc> ObsVsModel::make(Series s,
                                                           const Unit& in) {
  const auto in_requested_unit = [&in](TimeSeries& series) {
    return convert(std::move(series), in)
        .transform_error([](const UnitError&) {  // the series have their units
          return ComparisonErrc::requested_unit_incompatible;
        });
  };
  return comparable(s.observed.meta(), s.modeled.meta())
      .and_then([&] { return in_requested_unit(s.observed); })
      .and_then([&](TimeSeries observed) {
        return in_requested_unit(s.modeled).transform([&](TimeSeries modeled) {
          return ObsVsModel{std::move(observed), std::move(modeled), in};
        });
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
    return step_between(before.time, after.time);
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
                                           const TimeRange& asked) {
  // Not cut to the run: outside it no observation has values on both sides.
  const Track observed = track_of(pair.observed(), asked);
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
  const auto too_long =
      positions(observed) |
      std::views::transform([&](std::size_t i) -> std::optional<milliseconds> {
        const auto around = bracket_of(i);
        return around and around->step() > longest_filled_step
                   ? std::optional{around->step()}
                   : std::nullopt;
      });
  const auto shortest = std::accumulate(
      too_long.begin(), too_long.end(), std::optional<milliseconds>{},
      [](const auto& a, const auto& b) {
        return detail::join_optional(a, b, [](milliseconds x, milliseconds y) {
          return std::min(x, y);
        });
      });
  if (not shortest) {
    return std::unexpected{MatchError{TooFewTimes{.matched = values.size()}}};
  }
  return std::unexpected{MatchError{StepTooLong{.step = *shortest}}};
}

bool peak_is_lowest(const QuantityId& quantity) {
  return quantity == QuantityId{Quantity::air_pressure};
}

std::expected<TimeSeries, MatchError> misfit(const ObsVsModel& pair,
                                             const TimeRange& asked) {
  return matched(pair, asked).transform([&](const Matched& m) {
    const Track observed = track_of(pair.observed(), asked);
    const std::span<const MatchedValue> values = m.values();
    std::vector<Sample> samples = to_vector(
        positions(observed) | std::views::transform([&](std::size_t i) {
          const Time t = observed.times[i];
          const auto at =
              std::ranges::lower_bound(values, t, {}, &MatchedValue::time);
          if (at != values.end() and at->time == t) {
            return finite_or_missing(at->modeled - at->observed);
          }
          return observed.samples[i].is_dry() ? Sample{Dry{}}
                                              : Sample{Missing{}};
        }));
    return TimeSeries{detail::CoreAccess::key(),
                      TimeAxis{observed.times.begin(), observed.times.end()},
                      std::move(samples),
                      SeriesMeta::make({.quantity = Quantity::difference,
                                        .label = difference_label(
                                            pair.modeled().meta().label(),
                                            pair.observed().meta().label()),
                                        .unit = pair.unit()})};
  });
}

std::vector<Time> common_times(std::span<const Matched> all) {
  if (all.empty()) {
    return {};
  }
  return std::accumulate(
      all.begin() + 1, all.end(),
      to_vector(all.front().values() |
                std::views::transform(&MatchedValue::time)),
      [](const std::vector<Time>& common, const Matched& next) {
        std::vector<Time> both;
        std::ranges::set_intersection(
            common, next.values() | std::views::transform(&MatchedValue::time),
            std::back_inserter(both));
        return both;
      });
}

std::expected<Matched, TooFewTimes> at_times(const Matched& m,
                                             std::span<const Time> times) {
  auto values =
      to_vector(m.values() | std::views::filter([times](const MatchedValue& v) {
                  return std::ranges::binary_search(times, v.time);
                }));
  if (values.size() < 2) {
    return std::unexpected{TooFewTimes{.matched = values.size()}};
  }
  return Matched{std::move(values), m.quantity(), m.unit()};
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
  // The current's speed is no quantity of the registry.
  const bool is_magnitude = is_one_of(quantity, magnitudes) or
                            token(quantity) == detail::current_speed_token;
  if (not is_magnitude or observed_mean <= 0.0) {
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
  return step_between(ends.last_before.value_or(track.compared.begin()),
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

bool is_gap(const Track& track, const Stretch& s, milliseconds longest) {
  return s.dry or length(track, s.ends) > longest;
}

// The gap that holds or touches `t`.
std::optional<Gap> gap_at(const Track& track, Time t, milliseconds longest) {
  return find_map(stretches_around(track, t), [&](const Stretch& s) {
    return is_gap(track, s, longest) ? std::optional{s.ends} : std::nullopt;
  });
}

// Whether no value stands between `t` and an end of the time compared.
bool at_edge(const Track& track, Time t) {
  return std::ranges::any_of(stretches_around(track, t), [](const Stretch& s) {
    return not s.ends.last_before or not s.ends.first_after;
  });
}

Extreme peak_of(const ValueSummary& s, const QuantityId& quantity) {
  return peak_is_lowest(quantity) ? s.min() : s.max();
}

// The peak that begins with `first`, the first of its values in `track`. Up
// to the next other value or Dry sample; Missing ones between are passed over
// (more than a few are a gap, and then there is no peak to give).
Peak peak_from(const Track& track, const Extreme& first) {
  const auto from = static_cast<std::size_t>(
      std::ranges::lower_bound(track.times, first.time) - track.times.begin());
  const auto rest = track.samples.subspan(from);
  const auto end = std::ranges::find_if(rest, [&first](const Sample& s) {
    return not s.is_missing() and s.value() != std::optional{first.value};
  });
  const auto same = rest.first(static_cast<std::size_t>(end - rest.begin())) |
                    std::views::reverse;
  const auto last = std::ranges::find_if(same, &Sample::is_value);
  const auto after_first = static_cast<std::size_t>(same.end() - last) - 1;
  return {.value = first.value,
          .first = first.time,
          .last = track.times[from + after_first]};
}

// How well the time of `peak` is known: the spacing of the values around it,
// or its length.
milliseconds timing_of(const Track& track, const Peak& peak) {
  const Stretch before = stretches_around(track, peak.first).front();
  const Stretch after = stretches_around(track, peak.last).back();
  return std::max(
      {length(track, before.ends), length(track, after.ends), peak.length()});
}

// The times at which `track` has the value of its peak: on a plateau the
// first time and the last count alike, and so does an equal peak elsewhere.
auto times_of(const Track& track, const Extreme& peak) {
  return positions(track) |
         std::views::filter([&track, value = peak.value](std::size_t i) {
           return track.samples[i].value() == std::optional{value};
         }) |
         std::views::transform(
             [&track](std::size_t i) { return track.times[i]; });
}

// The first gap of `other` at any of these times.
std::optional<Gap> gap_at_peak(const Track& track, const Extreme& peak,
                               const Track& other,
                               milliseconds longest = longest_filled_step) {
  return find_map(times_of(track, peak),
                  [&](Time t) { return gap_at(other, t, longest); });
}

// peak_of the summary of `track`, which a row of Compare cannot wait for.
std::optional<Extreme> top_of(const Track& track, const QuantityId& quantity) {
  const double sign = peak_is_lowest(quantity) ? -1.0 : 1.0;
  // No value is less than any, and of equal ones the first is given.
  const auto top =
      std::ranges::max_element(track.samples, {}, [sign](const Sample& s) {
        return s.value().transform([sign](double v) { return sign * v; });
      });
  if (top == track.samples.end()) {
    return std::nullopt;
  }
  return top->value().transform([&](double value) {
    return Extreme{
        .value = value,
        .time =
            track.times[static_cast<std::size_t>(top - track.samples.begin())]};
  });
}

// The samples at most peak_reach from `peak`, which is in the time compared.
// The ends of that are compared with, never added to past it, so no sum
// overflows.
Track near(const TimeSeries& model, const TimeRange& compared,
           const Peak& peak) {
  const Time begin = step_between(compared.begin(), peak.first) <= peak_reach
                         ? compared.begin()
                         : peak.first - peak_reach;
  const Time end = step_between(peak.last, compared.end()) <= peak_reach
                       ? compared.end()
                       : peak.last + peak_reach + milliseconds{1};
  return track_of(model, TimeRange::make(begin, end).value_or(compared));
}

std::optional<ValueSummary> summary(const Track& track) {
  return summarize(track.times, track.samples).summary();
}

PeakResult peaks_within(const ObsVsModel& pair, const TimeRange& compared) {
  const Track observed = track_of(pair.observed(), compared);
  const Track modeled = track_of(pair.modeled(), compared);
  const auto highest = [&pair](const ValueSummary& s) {
    return peak_of(s, pair.observed().meta().quantity());
  };
  const auto run = summary(modeled);
  const auto observed_top = summary(observed).transform(highest);
  if (not observed_top) {
    return PeakWithheld{
        NotObserved{.gap = {}, .modeled = run.transform(highest)}};
  }
  if (not run) {
    return PeakWithheld{NotModeled{.gap = {}, .observed = *observed_top}};
  }
  const Extreme run_top = highest(*run);

  // The model's highest value goes first: its gap is the one in the storm.
  const auto unobserved = gap_at_peak(modeled, run_top, observed).or_else([&] {
    return gap_at_peak(observed, *observed_top, observed);
  });
  if (unobserved) {
    return PeakWithheld{NotObserved{.gap = *unobserved, .modeled = run_top}};
  }
  if (std::ranges::any_of(times_of(observed, *observed_top),
                          [&](Time t) { return at_edge(observed, t); })) {
    return PeakWithheld{AtEdge{.observed = *observed_top, .modeled = run_top}};
  }
  if (const auto gap = gap_at_peak(observed, *observed_top, modeled)) {
    return PeakWithheld{NotModeled{.gap = *gap, .observed = *observed_top}};
  }

  // The observed peak is outside every gap of the model, which therefore has a
  // value within longest_filled_step of it, and so within reach.
  static_assert(longest_filled_step <= peak_reach);
  const Peak observed_peak = peak_from(observed, *observed_top);
  const Track reach = near(pair.modeled(), compared, observed_peak);
  const auto nearby = summary(reach);
  assert(nearby.has_value());
  const ValueSummary around = nearby.value_or(*run);
  const Extreme modeled_top = highest(around);
  if (const auto gap = gap_at_peak(reach, modeled_top, modeled)) {
    return PeakWithheld{NotModeled{.gap = *gap, .observed = *observed_top}};
  }
  if (around.first().value == modeled_top.value or
      around.last().value == modeled_top.value) {
    return PeakWithheld{
        NoPeakNearby{.observed = *observed_top, .modeled = run_top}};
  }
  const Peak modeled_peak = peak_from(reach, modeled_top);
  return PeakDifference{.unit = pair.unit(),
                        .observed = observed_peak,
                        .modeled = modeled_peak,
                        .step = std::max(timing_of(observed, observed_peak),
                                         timing_of(modeled, modeled_peak)),
                        .beyond_reach = run_top.value == modeled_top.value
                                            ? std::nullopt
                                            : std::optional{run_top}};
}

}  // namespace

PeakResult peaks(const ObsVsModel& pair, const TimeRange& asked) {
  // At another time than the run's nothing is modeled; what was observed in
  // `asked` still says which peak that is about.
  return peaks_within(pair, time_compared(pair, asked).value_or(asked));
}

std::optional<PeaksApart> peaks_apart(const PeakSide& one,
                                      const PeakSide& other,
                                      const TimeRange& within) {
  const Track mine = track_of(one.series, within);
  const Track theirs = track_of(other.series, within);
  const std::optional<Extreme> top = top_of(mine, one.series.meta().quantity());
  const std::optional<Extreme> their_top =
      top_of(theirs, other.series.meta().quantity());
  if (not top or not their_top) {
    return std::nullopt;
  }
  const bool by_one =
      gap_at_peak(theirs, *their_top, mine, one.longest_step).has_value();
  const bool by_other =
      gap_at_peak(mine, *top, theirs, other.longest_step).has_value();
  const bool beside_own =
      gap_at_peak(mine, *top, mine, one.longest_step).has_value() or
      gap_at_peak(theirs, *their_top, theirs, other.longest_step).has_value();
  // Two that stop together miss each other's peak only as they miss their own.
  if (beside_own and by_one == by_other) {
    return PeakMissed::beside_gap;
  }
  if (by_one or by_other) {
    return by_one and by_other ? PeakMissed::by_both
           : by_one            ? PeakMissed::by_one
                               : PeakMissed::by_other;
  }
  const Peak peak = peak_from(mine, *top);
  const Peak their_peak = peak_from(theirs, *their_top);
  return PeakPair{
      .one = peak,
      .other = their_peak,
      .step = std::max(timing_of(mine, peak), timing_of(theirs, their_peak))};
}

}  // namespace mov::core
