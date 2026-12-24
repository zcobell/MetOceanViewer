// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <variant>

#include "mov/core/series_ops.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

/// A compare member (docs/chart-design.md section 6.3): what is asked of its
/// station, and which of its series the set's measure draws, or why none.
/// Its place and letter are a CompareSlot (compare_slot.hpp).
namespace mov::view {

namespace detail {

template <class Choice>
struct WithoutNoStation;
template <class... T>
struct WithoutNoStation<std::variant<NoStation, T...>> {
  using type = std::variant<T...>;
};

}  // namespace detail

/// What is asked of a member: a StationChoice that names a station. A member
/// keeps no StationRef beside it (station_of), so the two cannot disagree.
using MemberChoice = detail::WithoutNoStation<StationChoice>::type;

/// The choice as a member's; nullopt for NoStation alone.
[[nodiscard]] std::optional<MemberChoice> as_member(
    const StationChoice& choice);

/// The member's choice as query_state.hpp's functions take it (relist,
/// adopt_series, edited_request). None of them turns it into NoStation, so
/// as_member of their result always has a value.
[[nodiscard]] StationChoice station_choice(const MemberChoice& member);

/// The station the member is.
[[nodiscard]] StationRef station_of(const MemberChoice& member);

/// What a compare chart draws of every member. A display choice: changing it
/// fetches nothing (K11).
enum class Measure : std::uint8_t { observed, predicted, residual };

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

/// The one series of `display` that `measure` draws, as an index into
/// DisplayedSeries::series, or why there is none.
///
/// - observed: the first observed series; else the first other one (a wind
///   speed, a wave height); else the prediction, which is all a gauge-less
///   prediction station has. A caller that names the line reads its role:
///   ShownSeries::role() is then `predicted`.
/// - predicted: the prediction, with or without observations beside it.
/// - residual: the pair's difference (core::residual).
///
/// It goes by the series' roles alone, so a series that is empty or all
/// Missing is still the measure's: its row says that it has no values.
[[nodiscard]] std::expected<std::size_t, SitsOut> member_series(
    Measure measure, const DisplayedSeries& display);

}  // namespace mov::view
