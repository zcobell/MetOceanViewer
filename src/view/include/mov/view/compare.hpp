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
#include <variant>

#include "mov/core/series_ops.hpp"
#include "mov/view/series_display.hpp"

/// What a compare chart draws of a member (docs/chart-design.md section 6.3):
/// which of its series the set's measure is, or why none. The panel and the
/// export (export.hpp) ask the same. What is asked of its station is a
/// MemberChoice (query_state.hpp); its place and letter are a CompareSlot
/// (compare_slot.hpp).
namespace mov::view {

/// What a compare chart draws of every member, in the order that the user is
/// offered them (measures). A display choice: changing it fetches nothing
/// (K11).
enum class Measure : std::uint8_t { observed, predicted, residual };

/// What a measure is, for whoever words a line under it. (Which series it
/// draws is member_series'.)
struct MeasureFacts {
  /// It is the difference of two series. So its extreme is no peak but the
  /// largest one, up or down, and it can have the quantity `difference`, which
  /// does not say of what.
  bool is_difference;
};

/// nullopt for a value that is no Measure. The compiler asks for the case of a
/// new one, and with it `measures` has it.
[[nodiscard]] constexpr std::optional<MeasureFacts> measure_facts(
    Measure measure) noexcept {
  switch (measure) {
    case Measure::observed:
    case Measure::predicted:
      return MeasureFacts{.is_difference = false};
    case Measure::residual:
      return MeasureFacts{.is_difference = true};
  }
  return std::nullopt;
}

[[nodiscard]] constexpr bool is_difference(Measure measure) noexcept {
  const std::optional<MeasureFacts> facts = measure_facts(measure);
  return facts and facts->is_difference;
}

/// Every measure, in order. From 0 up to the first value without facts, so that
/// a new enumerator is among them by itself.
inline constexpr auto measures = [] {
  constexpr auto at = [](std::size_t i) { return static_cast<Measure>(i); };
  constexpr std::size_t count = *std::ranges::find_if_not(
      std::views::iota(std::size_t{0}),
      [at](std::size_t i) { return measure_facts(at(i)).has_value(); });
  std::array<Measure, count> out{};
  std::ranges::transform(std::views::iota(std::size_t{0}, count), out.begin(),
                         at);
  return out;
}();

/// The member has nothing observed.
struct NoObservations {
  friend constexpr bool operator==(NoObservations, NoObservations) = default;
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

/// Why a member stays in the set without a line ("sits out").
using SitsOut = std::variant<NoObservations, NoPredictions, ResidualUndefined>;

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
member_series(Measure measure,
              const std::shared_ptr<const DisplayedSeries>& display);

/// Whether `series`, drawn for `measure`, is a prediction in place of the
/// observations asked for. Whoever names the line says so, lest it pass for
/// an observation. Asked for itself, a prediction is no stand-in.
[[nodiscard]] bool is_stand_in(Measure measure, const ShownSeries& series);

}  // namespace mov::view
