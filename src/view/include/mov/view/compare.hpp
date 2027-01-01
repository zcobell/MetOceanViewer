// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"

/// What a compare chart draws of a member (docs/chart-design.md section 6.3):
/// which of its series the set's measure is, or why none. The panel and the
/// export (export.hpp) ask the same. What is asked of its station is a
/// MemberChoice (query_state.hpp); its place and letter are a CompareSlot
/// (compare_slot.hpp).
namespace mov::view {

/// What a compare chart draws of every member's own series, in the order that
/// the user is offered them (series_measures).
enum class SeriesMeasure : std::uint8_t { observed, predicted, residual };

/// What a measure is, for whoever words a line under it. (Which series it
/// draws is member_series'.)
struct MeasureFacts {
  /// It is the difference of two series. So its extreme is no peak but the
  /// largest one, up or down, and it can have the quantity `difference`, which
  /// does not say of what.
  bool is_difference;
};

/// nullopt for a value that is no SeriesMeasure. The compiler asks for the case
/// of a new one, and with it `series_measures` has it.
[[nodiscard]] constexpr std::optional<MeasureFacts> measure_facts(
    SeriesMeasure measure) noexcept {
  switch (measure) {
    case SeriesMeasure::observed:
    case SeriesMeasure::predicted:
      return MeasureFacts{.is_difference = false};
    case SeriesMeasure::residual:
      return MeasureFacts{.is_difference = true};
  }
  return std::nullopt;
}

[[nodiscard]] constexpr bool is_difference(SeriesMeasure measure) noexcept {
  const std::optional<MeasureFacts> facts = measure_facts(measure);
  return facts and facts->is_difference;
}

/// Every measure, in order. From 0 up to the first value without facts, so that
/// a new enumerator is among them by itself.
inline constexpr auto series_measures = [] {
  constexpr auto at = [](std::size_t i) {
    return static_cast<SeriesMeasure>(i);
  };
  constexpr std::size_t count = *std::ranges::find_if_not(
      std::views::iota(std::size_t{0}),
      [at](std::size_t i) { return measure_facts(at(i)).has_value(); });
  std::array<SeriesMeasure, count> out{};
  std::ranges::transform(std::views::iota(std::size_t{0}, count), out.begin(),
                         at);
  return out;
}();

/// The series of the run `layer` at the station of it that has the member as
/// its gauge.
struct ModelMeasure {
  LayerId layer;
  friend constexpr bool operator==(ModelMeasure, ModelMeasure) = default;
};
/// That less what the member observed.
struct ModelMinusObserved {
  LayerId layer;
  friend constexpr bool operator==(ModelMinusObserved,
                                   ModelMinusObserved) = default;
};
/// What a compare chart draws of every member. A display choice: changing it
/// fetches nothing.
using Measure = std::variant<SeriesMeasure, ModelMeasure, ModelMinusObserved>;

/// The run that `measure` is of; nullopt for one of the members' own series.
[[nodiscard]] std::optional<LayerId> run_of(const Measure& measure);
[[nodiscard]] bool is_difference(const Measure& measure);

/// Every measure of a project with these runs, in the order that the user is
/// offered them: the members' own, then two of each run.
[[nodiscard]] std::vector<Measure> measures(std::span<const LayerId> runs);

/// The member has nothing observed.
struct NoObservations {
  friend constexpr bool operator==(NoObservations, NoObservations) = default;
};
/// All that the member has is a direction, and a run is not compared by one.
struct OnlyDirection {
  friend constexpr bool operator==(OnlyDirection, OnlyDirection) = default;
};
/// The member has no prediction: a wave height, a gauge without tides.
struct NoPredictions {
  friend constexpr bool operator==(NoPredictions, NoPredictions) = default;
};
/// The member has both, and their difference is not defined.
struct ResidualUndefined {
  core::ResidualErrc why;
  friend constexpr bool operator==(ResidualUndefined,
                                   ResidualUndefined) = default;
};

/// No station of the run has the member as its gauge.
struct NoStationOfRun {
  friend constexpr bool operator==(NoStationOfRun, NoStationOfRun) = default;
};
/// What the member has cannot be taken from the run's series.
struct NotSubtracted {
  NotCompared why;
  /// What of the member it is.
  ComparedWith against;
  /// Of the two series; nullopt for one that states none.
  std::optional<core::VerticalDatum> gauge_datum;
  std::optional<core::VerticalDatum> run_datum;
  friend bool operator==(const NotSubtracted&, const NotSubtracted&) = default;
};

/// Why a member stays in the set without a line ("sits out").
using SitsOut = std::variant<NoObservations, OnlyDirection, NoPredictions,
                             ResidualUndefined, NoStationOfRun, NotSubtracted>;

/// What a run gives a member to draw.
struct RunLines {
  /// All that the run's station has. Never null.
  std::shared_ptr<const DisplayedSeries> run;
  /// Of those the one of what the member is compared by. Never null.
  std::shared_ptr<const ShownSeries> model;
  /// That less what the member observed, or its predicted tide where the user
  /// compares the run with it, at the member's times; or why there is none.
  std::expected<std::shared_ptr<const ShownSeries>, SitsOut> minus_observed;
  friend bool operator==(const RunLines&, const RunLines&) = default;
};
using RunAnswer = std::expected<RunLines, SitsOut>;

/// What a member with `display` is compared by: the quantity of its observed
/// line, where a predicted level is a water level. NoObservations without a
/// line, and OnlyDirection for a direction.
[[nodiscard]] std::expected<core::QuantityId, SitsOut> compared_quantity(
    const std::shared_ptr<const DisplayedSeries>& display);

/// The lines of the run's station whose series are `run`, for `member`, which
/// is its gauge. Both in the display units. O(n log m), and draws the
/// difference (ShownSeries::make): run it on the pool. Precondition: neither is
/// null.
[[nodiscard]] RunAnswer run_lines(
    const std::shared_ptr<const DisplayedSeries>& member,
    const std::shared_ptr<const DisplayedSeries>& run,
    const ComparedWith& against, const core::QuantityId& quantity);
/// The lines of a member that is a station of the run itself: its own series,
/// and no difference, as nothing was observed there.
[[nodiscard]] RunAnswer own_run_lines(
    const std::shared_ptr<const DisplayedSeries>& member);

/// What `lines` has for `measure`. Precondition: that is one of a run.
[[nodiscard]] std::expected<std::shared_ptr<const ShownSeries>, SitsOut>
run_series(const Measure& measure, const RunLines& lines);

/// The one series of `display` that `measure` draws, sharing the whole of it,
/// or why there is none. Precondition: `display` is not null.
///
/// - observed: of a run's station its water level, else its first series; else
///   the first observed series; else the first other one (a wind
///   speed, a wave height); else the prediction, which is all a gauge-less
///   prediction station has: is_stand_in() of it.
/// - predicted: the prediction, with or without observations beside it.
/// - residual: the pair's difference (core::residual).
///
/// It goes by the series' roles alone, so a series that is empty or all
/// Missing is still the measure's: its row says that it has no values.
[[nodiscard]] std::expected<std::shared_ptr<const ShownSeries>, SitsOut>
member_series(SeriesMeasure measure,
              const std::shared_ptr<const DisplayedSeries>& display);

/// Whether `series`, drawn for `measure`, is a prediction in place of the
/// observations asked for. Whoever names the line says so, lest it pass for
/// an observation. Asked for itself, a prediction is no stand-in.
[[nodiscard]] bool is_stand_in(const Measure& measure,
                               const ShownSeries& series);

}  // namespace mov::view
