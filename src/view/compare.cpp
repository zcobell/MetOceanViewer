// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/compare.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <optional>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

/// The first series of `role`.
std::optional<std::size_t> first_of(SeriesRole role,
                                    const DisplayedSeries& display) {
  const auto found =
      std::ranges::find(display.series, role, &ShownSeries::role);
  if (found == display.series.end()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(found - display.series.begin());
}

/// `index`, or `why` there is none.
std::expected<std::size_t, SitsOut> series_or(
    const std::optional<std::size_t>& index, const SitsOut& why) {
  if (index) {
    return *index;
  }
  return std::unexpected{why};
}

/// Why `display`, which has no residual, has none. With a prediction it is
/// the observed half that is missing; without one it is the prediction (a wave
/// height, a gauge without tides).
SitsOut no_residual(const DisplayedSeries& display) {
  if (display.residual_error) {
    return ResidualUndefined{.why = *display.residual_error};
  }
  if (display.series.empty() or first_of(SeriesRole::predicted, display)) {
    return NoObservations{};
  }
  return NoPredictions{};
}

}  // namespace

std::optional<MemberChoice> as_member(const StationChoice& choice) {
  return std::visit(
      core::Overloaded{[](const NoStation&) -> std::optional<MemberChoice> {
                         return std::nullopt;
                       },
                       [](const auto& station) -> std::optional<MemberChoice> {
                         return MemberChoice{station};
                       }},
      choice);
}

StationChoice station_choice(const MemberChoice& member) {
  return std::visit([](const auto& c) { return StationChoice{c}; }, member);
}

StationRef station_of(const MemberChoice& member) {
  // The provider is in the id's type, so a new network's choice needs no
  // line here.
  const auto listed = []<core::Provider P>(const core::StationId<P>& id) {
    return StationRef{CatalogRef<P>{.id = id}};
  };
  return std::visit(
      core::Overloaded{
          [](const ProjectStation& c) { return StationRef{c.ref}; },
          [&](const CoopsChoice& c) { return listed(c.station()); },
          [&](const auto& c) { return listed(c.station); }},
      member);
}

std::expected<std::size_t, SitsOut> member_series(
    Measure measure, const DisplayedSeries& display) {
  const auto first = [&display](SeriesRole role) {
    return first_of(role, display);
  };
  switch (measure) {
    case Measure::observed:
      return series_or(
          first(SeriesRole::observed)
              .or_else([&] { return first(SeriesRole::other); })
              .or_else([&] { return first(SeriesRole::predicted); }),
          NoObservations{});
    case Measure::predicted:
      return series_or(first(SeriesRole::predicted), NoPredictions{});
    case Measure::residual:
      break;
  }
  return series_or(first(SeriesRole::residual), no_residual(display));
}

}  // namespace mov::view
