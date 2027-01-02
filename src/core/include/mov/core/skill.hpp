// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

// How well a model's series agrees with an observed one
// (docs/phase6-design.md sections 3.2 and 3.3): the two as a checked pair, the
// values at matched times, the measures over them, and the difference of the
// peaks. residual (series_ops.hpp) is the other comparison: two series of one
// network, at equal times only.

namespace mov::core {

/// Why two series cannot be compared, in the order the checks run.
enum class ComparisonErrc : std::uint8_t {
  quantities_differ,      // not the same quantity (generic ones: not one token)
  direction,              // 359 and 1 degrees are 2 apart, not 358
  observed_unit_unknown,  // the series has no unit
  modeled_unit_unknown,
  units_incompatible,  // neither converts into the other
  // For a quantity that can carry a datum (datum_applicable):
  observed_datum_unknown,
  modeled_datum_unknown,
  // The datum is a station's own (STND, its zero, or CD, chart datum there),
  // which no other station has, even when both series name the same one:
  observed_station_zero,
  modeled_station_zero,
  datums_differ,  // two datums that are comparable, and not one
  // Only from ObsVsModel::make:
  requested_unit_incompatible,  // the two compare, but not in that unit
};

/// Whether an observed and a modeled series with this metadata can be
/// compared: of one quantity, or a modeled water level with the predicted tide
/// in the observed one's place (plan decision 160). It needs no samples, so a
/// caller that would copy or fetch a series to compare it asks first.
[[nodiscard]] std::expected<void, ComparisonErrc> comparable(
    const SeriesMeta& observed, const SeriesMeta& modeled);

/// An observed series and a model's, proven comparable and in one unit. Only
/// `make` builds one, so what takes one needs no check of its own.
class ObsVsModel {
 public:
  /// The input of make, named so that the two cannot be swapped by position.
  struct Series {
    TimeSeries observed;
    TimeSeries modeled;
  };

  /// The two in unit `in`, the one the results are shown in: a bias or an
  /// RMSE must not be converted afterwards, since a difference of 1 degree
  /// Celsius would become 33.8 degrees Fahrenheit. The metadata is checked
  /// (`comparable`) before anything is converted. A value that overflows in
  /// the conversion becomes Missing.
  [[nodiscard]] static std::expected<ObsVsModel, ComparisonErrc> make(
      Series s, const Unit& in);

  [[nodiscard]] const TimeSeries& observed() const& noexcept {
    return observed_;
  }
  [[nodiscard]] const TimeSeries& observed() const&& = delete;
  [[nodiscard]] const TimeSeries& modeled() const& noexcept { return modeled_; }
  [[nodiscard]] const TimeSeries& modeled() const&& = delete;
  /// The unit of both.
  [[nodiscard]] const Unit& unit() const& noexcept { return unit_; }
  [[nodiscard]] const Unit& unit() const&& = delete;

  friend bool operator==(const ObsVsModel&, const ObsVsModel&) = default;

 private:
  ObsVsModel(TimeSeries observed, TimeSeries modeled, Unit unit) noexcept
      : observed_{std::move(observed)},
        modeled_{std::move(modeled)},
        unit_{std::move(unit)} {}

  TimeSeries observed_;
  TimeSeries modeled_;
  Unit unit_;
};

/// The longest step between two values that is filled in: the model is
/// interpolated across it, and a series without a value for longer has a gap.
/// An hour, which is what people are told, and a minute for runs whose time
/// step does not divide the hour (0.7 s gives 3,600.1 s).
inline constexpr std::chrono::milliseconds told_filled_step =
    std::chrono::hours{1};
inline constexpr std::chrono::milliseconds longest_filled_step =
    told_filled_step + std::chrono::minutes{1};

/// The part of `asked` that the run covers, from its first sample to its last
/// (which is in the range); nullopt when the run is at another time, or
/// empty. The observations do not cut it: where they stop matters to peaks.
/// For display: `matched` and `peaks` take the range asked for.
[[nodiscard]] std::optional<TimeRange> time_compared(const ObsVsModel& pair,
                                                     const TimeRange& asked);

// ---- Matched times ----------------------------------------------------------

/// Both values at the time of an observation, in the unit of the pair.
struct MatchedValue {
  Time time;
  double observed;
  double modeled;
  friend constexpr bool operator==(const MatchedValue&,
                                   const MatchedValue&) = default;
};

/// Fewer than two matched times, and at an observation the model's values
/// stand farther apart than longest_filled_step. `step` is the shortest such
/// distance.
struct StepTooLong {
  std::chrono::milliseconds step;
  friend constexpr bool operator==(StepTooLong, StepTooLong) = default;
};
/// Fewer than two matched times, for any other reason.
struct TooFewTimes {
  std::size_t matched;  ///< 0 or 1
  friend constexpr bool operator==(TooFewTimes, TooFewTimes) = default;
};
using MatchError = std::variant<StepTooLong, TooFewTimes>;

/// The matched times of a pair, at least two, in time order. Only `matched` and
/// `at_times` build one.
class Matched {
 public:
  [[nodiscard]] std::span<const MatchedValue> values() const& noexcept {
    return values_;
  }
  [[nodiscard]] std::span<const MatchedValue> values() const&& = delete;
  [[nodiscard]] const QuantityId& quantity() const& noexcept {
    return quantity_;
  }
  [[nodiscard]] const QuantityId& quantity() const&& = delete;
  /// The unit of every value.
  [[nodiscard]] const Unit& unit() const& noexcept { return unit_; }
  [[nodiscard]] const Unit& unit() const&& = delete;

  friend bool operator==(const Matched&, const Matched&) = default;

 private:
  friend std::expected<Matched, MatchError> matched(const ObsVsModel& pair,
                                                    const TimeRange& asked);
  friend std::expected<Matched, TooFewTimes> at_times(
      const Matched& m, std::span<const Time> times);

  Matched(std::vector<MatchedValue> values, QuantityId quantity, Unit unit)
      : values_{std::move(values)},
        quantity_{std::move(quantity)},
        unit_{std::move(unit)} {}

  std::vector<MatchedValue> values_;
  QuantityId quantity_;
  Unit unit_;
};

/// The model at each observed value in `asked` (decision 131): its own
/// value at an equal time, else the linear interpolation between the samples
/// before and after, when both are values at most longest_filled_step apart.
/// So it is never carried across a Missing or Dry sample, nor past the ends
/// of the run. Only the observations are cut to `asked`: a model value just
/// outside still serves the interpolation. O(n log m).
[[nodiscard]] std::expected<Matched, MatchError> matched(
    const ObsVsModel& pair, const TimeRange& asked);

/// Modeled minus observed at every time of the observations in `asked`, with
/// the model's value as `matched` takes it. Missing where the model has none
/// there, so that a line breaks and does not pass over the gap; a Missing or a
/// Dry observation stays one. A `difference` in the unit of the pair, without a
/// datum, labeled "<modeled> - <observed>" as residual does.
/// With fewer than two values it is `matched`'s error. O(n log m).
[[nodiscard]] std::expected<TimeSeries, MatchError> misfit(
    const ObsVsModel& pair, const TimeRange& asked);

// Several runs beside one gauge can cover different times. Measured at the
// times that all of them have, they can be compared with each other.

/// The times that every one of `all` has, in order; none for no run.
[[nodiscard]] std::vector<Time> common_times(std::span<const Matched> all);
/// `m` at those of its times that are among `times`, which are in order.
[[nodiscard]] std::expected<Matched, TooFewTimes> at_times(
    const Matched& m, std::span<const Time> times);

// ---- Measures ---------------------------------------------------------------

/// The measures of decision 130 over the matched times, with e = modeled -
/// observed. A measure that does not exist for the data is nullopt.
struct Skill {
  Unit unit;    ///< of bias and rmse; the rest have none
  double bias;  ///< the mean of e
  double rmse;  ///< the root of the mean of e^2
  /// The squared correlation; not the uncentered R^2 of the HWM fit through
  /// zero. nullopt for two times, and when either series is constant.
  std::optional<double> r_squared;
  /// Willmott's index of agreement, in [0, 1]. nullopt when every value of
  /// both series is the observed mean.
  std::optional<double> willmott;
  /// Nash-Sutcliffe efficiency, at most 1 and unbounded below. nullopt when
  /// the observed series is constant.
  std::optional<double> nash_sutcliffe;
  /// rmse over the observed mean. nullopt when that is not positive, and for
  /// every quantity but the registry's wave height, wave periods, wind speed
  /// and gust: a level's mean depends on its datum.
  std::optional<double> scatter_index;
  friend bool operator==(const Skill&, const Skill&) = default;
};

/// The measures of the matched times, folded in time order, so the result is
/// reproducible bit for bit. NonFiniteMoments when a sum overflowed (values
/// near 1e154 and up).
[[nodiscard]] std::expected<Skill, NonFiniteMoments> skill(const Matched& m);

// ---- Peaks ------------------------------------------------------------------

/// How far from the observed peak, before its first time and after its last,
/// the model's is looked for: a month of spring tides must not give "14 days
/// late".
inline constexpr std::chrono::milliseconds peak_reach = std::chrono::hours{6};

/// Whether a peak of `quantity` is its lowest value: that of the air pressure.
[[nodiscard]] bool peak_is_lowest(const QuantityId& quantity);

/// A stretch without values that may hide a peak, by the values at its ends;
/// nullopt where the time compared begins or ends first. It is longer than
/// longest_filled_step, or has a Dry sample in it.
struct Gap {
  std::optional<Time> last_before;
  std::optional<Time> first_after;
  friend constexpr bool operator==(const Gap&, const Gap&) = default;
};

/// The peak of a series: a value, and the times from the first to the last of
/// the neighboring samples that have it. A gauge that rounds holds its highest
/// reading for a while, and the peak may have been at any time of that. An
/// equal value after a lower one is another peak.
struct Peak {
  double value;
  Time first;
  Time last;  // `first` for a single sample

  [[nodiscard]] constexpr std::chrono::milliseconds length() const noexcept {
    return last - first;
  }
  friend constexpr bool operator==(const Peak&, const Peak&) = default;
};

/// From the middle of `from` to the middle of `to`: positive when `to` is
/// later.
[[nodiscard]] constexpr std::chrono::milliseconds delay_between(
    const Peak& from, const Peak& to) noexcept {
  return ((to.first - from.first) + (to.last - from.last)) / 2;
}

/// `delay` between two peaks that are known to `step`: 0 for less than one,
/// else the nearest multiple of it (a half goes away from 0). As it is without
/// a step.
[[nodiscard]] constexpr std::chrono::milliseconds as_finely_as_known(
    std::chrono::milliseconds delay, std::chrono::milliseconds step) noexcept {
  const std::chrono::milliseconds size = delay.count() < 0 ? -delay : delay;
  if (size < step) {
    return std::chrono::milliseconds{0};
  }
  if (step.count() <= 0) {
    return delay;
  }
  const std::chrono::milliseconds rounded = ((size + (step / 2)) / step) * step;
  return delay.count() < 0 ? -rounded : rounded;
}

/// Both series have a peak that no gap can have cut short. Values are samples
/// as they are, never interpolated; of separate equal peaks the first. For
/// air pressure a peak is the lowest value.
struct PeakDifference {
  Unit unit;  ///< of every value here: the unit of the pair
  Peak observed;
  /// The model's, within peak_reach of the observed one.
  Peak modeled;
  /// How well the timing is known: the coarser spacing of the two series'
  /// values at their peaks, or the longer peak if that is more.
  std::chrono::milliseconds step;
  /// The model's highest value over the whole time compared, when it is
  /// another, higher one (for pressure: lower) beyond peak_reach.
  std::optional<Extreme> beyond_reach;

  /// Modeled minus observed.
  [[nodiscard]] constexpr double height() const noexcept {
    return modeled.value - observed.value;
  }
  /// Modeled minus observed, between the middles of the two peaks: positive
  /// when the model is late.
  [[nodiscard]] constexpr std::chrono::milliseconds delay() const noexcept {
    return delay_between(observed, modeled);
  }
  /// The delay as finely as it is known: 0 for less than one `step`, else the
  /// nearest multiple of it (a half goes away from 0). 0 reads "within step".
  [[nodiscard]] constexpr std::chrono::milliseconds rounded_delay()
      const noexcept {
    return as_finely_as_known(delay(), step);
  }

  friend constexpr bool operator==(const PeakDifference&,
                                   const PeakDifference&) = default;
};

// In what follows a peak is its first time, and values are in the unit of the
// pair.

/// The gauge may have missed the peak: its own stands beside `gap`, or the
/// model's highest value falls into it or touches it, or there is no observed
/// value (then `gap` is open at both ends).
struct NotObserved {
  Gap gap;
  /// The model's peak over the time compared; nullopt without a value.
  std::optional<Extreme> modeled;
  friend constexpr bool operator==(const NotObserved&,
                                   const NotObserved&) = default;
};
/// The observations are highest at the first or the last value of the time
/// compared, with no gap there: the gauge did not stop, the range or the run
/// did, and the water may have been higher outside it.
struct AtEdge {
  Extreme observed;
  Extreme modeled;  ///< the model's peak over the time compared
  friend constexpr bool operator==(const AtEdge&, const AtEdge&) = default;
};
/// The observed peak falls into a gap of the model or touches it, or the
/// model's peak near it touches one, or the model has no value.
struct NotModeled {
  Gap gap;
  Extreme observed;
  friend constexpr bool operator==(const NotModeled&,
                                   const NotModeled&) = default;
};
/// Within peak_reach of the observed peak the model is highest at the edge:
/// it is rising or falling there and has no peak.
struct NoPeakNearby {
  Extreme observed;
  Extreme modeled;  ///< the model's peak over the time compared
  friend constexpr bool operator==(const NoPeakNearby&,
                                   const NoPeakNearby&) = default;
};
/// Why there is no difference to give, the first that holds in this order.
using PeakWithheld =
    std::variant<NotObserved, AtEdge, NotModeled, NoPeakNearby>;
using PeakResult = std::variant<PeakDifference, PeakWithheld>;

/// The model's peak against the observed one in time_compared(pair, asked).
/// Withheld when a gap may hide either: a gauge that fails in the storm would
/// otherwise report its highest later tide. Where a series reaches its peak
/// value more than once, a gap or an edge beside any of these times counts.
[[nodiscard]] PeakResult peaks(const ObsVsModel& pair, const TimeRange& asked);

// ---- The peaks of two places ------------------------------------------------

/// A series whose peak is told against another's. It is read while the call
/// lasts.
struct PeakSide {
  const TimeSeries& series;
  /// What is no gap of it: longer for one whose values stand farther apart by
  /// themselves, as daily ones do.
  std::chrono::milliseconds longest_step = longest_filled_step;
};

/// The peak of each, in its own unit.
struct PeakPair {
  Peak one;
  Peak other;
  /// How well the time between them is known, as PeakDifference::step.
  std::chrono::milliseconds step;
  friend constexpr bool operator==(const PeakPair&, const PeakPair&) = default;
};
/// Why two peaks say nothing of each other.
enum class PeakMissed : std::uint8_t {
  by_one,    ///< a gap of `one` holds or touches the peak of `other`
  by_other,  ///< the other way round
  by_both,
  /// One of them is highest beside a gap of its own.
  beside_gap,
};
using PeaksApart = std::variant<PeakPair, PeakMissed>;

/// The peaks of two series in `within`, which need not be of one place: with
/// the peaks and the gaps of peaks(), but without its reach, as a surge takes
/// its time from one gauge to the next, and with a peak at an edge. nullopt
/// when either has no value there. Precondition: both are of one quantity.
/// O(n).
[[nodiscard]] std::optional<PeaksApart> peaks_apart(const PeakSide& one,
                                                    const PeakSide& other,
                                                    const TimeRange& within);

}  // namespace mov::core
