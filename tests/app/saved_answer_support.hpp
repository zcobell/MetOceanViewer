// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A session's answers for the tests: what one run fetched and showed, for
// another run to restore.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::test::app {

/// Not the catalogs' names and places, so that a test sees where one is from.
[[nodiscard]] inline core::StationText kept_name() {
  auto name = core::StationText::make("As it was saved");
  REQUIRE(name.has_value());
  return *std::move(name);
}
[[nodiscard]] inline core::Location kept_place() {
  const auto at = core::Location::make({.lat = 12.5, .lon = -45.25});
  REQUIRE(at.has_value());
  return *at;
}

/// What `rig`'s Details shows, as a session keeps it.
[[nodiscard]] inline mov::app::SharedAnswer kept_by(const DetailsRig& rig) {
  const auto* const ready = std::get_if<mov::app::Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  const auto* const arrival =
      std::get_if<mov::app::FetchedArrival>(&ready->arrival);
  REQUIRE(arrival != nullptr);
  auto kept = mov::app::saved_answer(*arrival, kept_name(), kept_place());
  REQUIRE(kept != nullptr);
  return kept;
}

/// `range` as it was over the instants `at`, which must be its.
[[nodiscard]] inline core::ResolvedRange resolved(const core::QueryRange& range,
                                                  const core::TimeRange& at) {
  const auto made = core::ResolvedRange::make(range, at);
  REQUIRE(made.has_value());
  return *made;
}

/// `answer` with its parts changed by `change`.
template <class Change>
[[nodiscard]] mov::app::SharedAnswer changed(
    const mov::app::SharedAnswer& answer, Change change) {
  view::SavedAnswerParts parts = answer->parts();
  change(parts);
  return std::make_shared<const view::SavedAnswer>(std::move(parts));
}

/// Selects the station of `choice` in `rig` as a restore does.
inline void restore_choice(DetailsRig& rig, const view::SavedChoice& choice) {
  const view::MemberChoice made = view::from_saved(choice);
  rig.query.start_with(made);
  rig.select(view::station_of(made));
}

/// Asks `rig`'s query for `range`, which its station must allow.
inline void choose_range(DetailsRig& rig, const core::Between& range) {
  REQUIRE(
      rig.query.setCustomRange(range.range.begin().time_since_epoch().count(),
                               range.range.end().time_since_epoch().count()) ==
      mov::app::Query::RangeOutcome::Accepted);
}

/// The answer to `choice` that a run at `now` got, over `range` or the default
/// one.
[[nodiscard]] inline mov::app::SharedAnswer answered(
    const view::SavedChoice& choice,
    const std::optional<core::Between>& range = std::nullopt,
    core::Time now = test_now()) {
  DetailsRig rig{mov::test::providers::answer, true, now};
  restore_choice(rig, choice);
  if (range) {
    choose_range(rig, *range);
    rig.time.advance(0ms);
  }
  REQUIRE(rig.settle());
  return kept_by(rig);
}

/// Pensacola's `product` on `datum`.
[[nodiscard]] inline view::SavedChoice saved_pensacola(
    core::coops::ProductChoice product = core::coops::ObservedVsPredicted{},
    core::coops::Datum datum = core::coops::Datum::navd88) {
  return view::SavedCoops{
      .station = mov::test::providers::station<Coops>("8729840"),
      .wish = view::CoopsWish{
          .product = product, .datum = datum, .datum_by = view::DatumBy::user}};
}
[[nodiscard]] inline view::SavedChoice saved_buoy(
    std::optional<view::NdbcColumn> column = std::nullopt) {
  return view::NdbcChoice{
      .station = mov::test::providers::station<Ndbc>("41002"),
      .column = column};
}
/// The river's gage height.
[[nodiscard]] inline view::SavedChoice saved_river() {
  return view::SavedUsgs{
      .station = mov::test::providers::station<Usgs>("USGS-01646500"),
      .series = std::nullopt};
}

}  // namespace mov::test::app
