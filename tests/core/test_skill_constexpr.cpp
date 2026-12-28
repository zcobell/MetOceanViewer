// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/skill.hpp: the value types, what cannot
// be built, and the timing of a peak.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "test_helpers.hpp"

using mov::core::AtEdge;
using mov::core::Gap;
using mov::core::LengthUnit;
using mov::core::Matched;
using mov::core::MatchError;
using mov::core::NoPeakNearby;
using mov::core::NotModeled;
using mov::core::NotObserved;
using mov::core::ObsVsModel;
using mov::core::Peak;
using mov::core::PeakDifference;
using mov::core::PeakResult;
using mov::core::Skill;
using mov::core::TimeSeries;
using mov::test::at_ms;
using std::chrono::hours;
using std::chrono::milliseconds;
using std::chrono::minutes;

namespace {

// The model is `delay` later and 0.25 higher.
constexpr PeakDifference late_by(milliseconds delay, milliseconds step) {
  return PeakDifference{
      .unit = LengthUnit::meter,
      .observed = {.value = 1.5, .first = at_ms(0), .last = at_ms(0)},
      .modeled = {.value = 1.75,
                  .first = at_ms(delay.count()),
                  .last = at_ms(delay.count())},
      .step = step,
      .beyond_reach = std::nullopt};
}

template <class T>
concept ValueType = std::copyable<T> and std::equality_comparable<T> and
                    std::is_nothrow_move_constructible_v<T>;

template <class... Args>
concept Compares =
    requires(Args&&... args) { mov::core::peaks(std::forward<Args>(args)...); };

}  // namespace

TEST_CASE("the skill types are values", "[core][skill][constexpr]") {
  STATIC_REQUIRE(ValueType<ObsVsModel>);
  STATIC_REQUIRE(ValueType<Matched>);
  STATIC_REQUIRE(ValueType<MatchError>);
  STATIC_REQUIRE(ValueType<Skill>);
  STATIC_REQUIRE(ValueType<Gap>);
  STATIC_REQUIRE(ValueType<NotObserved>);
  STATIC_REQUIRE(ValueType<AtEdge>);
  STATIC_REQUIRE(ValueType<NotModeled>);
  STATIC_REQUIRE(ValueType<NoPeakNearby>);
  STATIC_REQUIRE(ValueType<PeakResult>);
}

TEST_CASE("only make and matched build what they prove",
          "[core][skill][constexpr]") {
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<ObsVsModel>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<ObsVsModel, TimeSeries, TimeSeries>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<Matched>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<Matched, std::vector<mov::core::MatchedValue>>);
  // Two series that nobody has checked have no peaks to compare.
  STATIC_REQUIRE(Compares<const ObsVsModel&, const mov::core::TimeRange&>);
  STATIC_REQUIRE_FALSE(
      Compares<ObsVsModel::Series, const mov::core::TimeRange&>);
}

TEST_CASE("PeakDifference: height and delay are modeled minus observed",
          "[core][skill][peaks][constexpr]") {
  STATIC_REQUIRE(late_by(minutes{84}, minutes{30}).height() == 0.25);
  STATIC_REQUIRE(late_by(minutes{84}, minutes{30}).delay() == minutes{84});
  STATIC_REQUIRE(late_by(minutes{-6}, minutes{6}).delay() == minutes{-6});
}

TEST_CASE("PeakDifference: the delay is between the middles",
          "[core][skill][peaks][constexpr]") {
  const auto delay = [](Peak observed, Peak modeled) {
    return PeakDifference{.unit = LengthUnit::meter,
                          .observed = observed,
                          .modeled = modeled,
                          .step = minutes{6},
                          .beyond_reach = std::nullopt}
        .delay();
  };
  constexpr Peak held{.value = 1.0, .first = at_ms(0), .last = at_ms(4000)};
  constexpr Peak sharp{.value = 1.0, .first = at_ms(2000), .last = at_ms(2000)};
  constexpr Peak late{.value = 1.0, .first = at_ms(9000), .last = at_ms(9000)};
  STATIC_REQUIRE(held.length() == milliseconds{4000});
  STATIC_REQUIRE(sharp.length() == milliseconds{0});
  STATIC_REQUIRE(delay(held, held) == milliseconds{0});
  STATIC_REQUIRE(delay(held, sharp) == milliseconds{0});
  STATIC_REQUIRE(delay(sharp, held) == milliseconds{0});
  STATIC_REQUIRE(delay(held, late) == milliseconds{7000});
  STATIC_REQUIRE(delay(late, held) == milliseconds{-7000});
}

TEST_CASE("PeakDifference: the delay is no finer than the step",
          "[core][skill][peaks][constexpr]") {
  const auto rounded = [](milliseconds delay, milliseconds step) {
    return late_by(delay, step).rounded_delay();
  };
  STATIC_REQUIRE(rounded(minutes{0}, minutes{30}) == minutes{0});
  STATIC_REQUIRE(rounded(minutes{29}, minutes{30}) == minutes{0});
  STATIC_REQUIRE(rounded(minutes{-29}, minutes{30}) == minutes{0});
  STATIC_REQUIRE(rounded(minutes{30}, minutes{30}) == minutes{30});
  STATIC_REQUIRE(rounded(minutes{84}, minutes{30}) == minutes{90});
  STATIC_REQUIRE(rounded(minutes{74}, minutes{30}) == minutes{60});
  STATIC_REQUIRE(rounded(minutes{75}, minutes{30}) == minutes{90});
  STATIC_REQUIRE(rounded(minutes{-75}, minutes{30}) == minutes{-90});
  STATIC_REQUIRE(rounded(hours{-1}, hours{1}) == hours{-1});
  STATIC_REQUIRE(rounded(minutes{42}, minutes{6}) == minutes{42});
}
