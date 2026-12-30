// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The limits of error classes as the user edits them: which classes they make,
// which one cannot be right, and the decimals they are written with.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <utility>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/class_limits.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using Why = view::LimitProblem::Why;

core::Length metres(double v) {
  return core::Length::in(v, core::LengthUnit::meter);
}

core::ErrorClasses edited() {
  return core::ErrorClasses::make({metres(-2), metres(-0.2), metres(-0.1),
                                   metres(0.05), metres(0.1), metres(0.2),
                                   metres(2)})
      .value();
}

/// The metre defaults with `text`, which is `number`, typed into limit `at`.
view::ClassLimits typed(std::size_t at, std::string text,
                        std::optional<double> number,
                        core::MarkUnit unit = core::MarkUnit::meter) {
  view::ClassLimits limits =
      view::limits_of(core::ErrorClasses::defaults(unit), unit);
  limits.limits.at(at) =
      view::TypedLimit{.text = std::move(text), .number = number};
  return limits;
}

}  // namespace

TEST_CASE("limits that nobody touched are the breaks they came from",
          "[view][limits]") {
  // A third of a metre has no last digit: a field could not give it back.
  const auto thirds =
      core::ErrorClasses::make({metres(-1), metres(-1.0 / 3), metres(0),
                                metres(1.0 / 3), metres(1), metres(1500),
                                metres(core::max_elevation_m)})
          .value();
  for (const core::MarkUnit unit :
       {core::MarkUnit::meter, core::MarkUnit::foot}) {
    const view::ClassLimits limits = view::limits_of(thirds, unit);
    CHECK(limits.unit == unit);
    CHECK(view::classes_of(limits) == thirds);
  }
}

TEST_CASE("a typed limit is a number of the file's unit", "[view][limits]") {
  const auto in_feet = view::classes_of(typed(6, "6", 6, core::MarkUnit::foot));
  REQUIRE(in_feet);
  CHECK(in_feet->breaks()[6] == core::Length::in(6, core::LengthUnit::foot));
  // The others are as they were.
  const auto as_were = core::ErrorClasses::feet_default();
  CHECK(std::ranges::equal(in_feet->breaks().first<6>(),
                           as_were.breaks().first<6>()));
  const auto in_metres = view::classes_of(typed(6, "6", 6));
  REQUIRE(in_metres);
  CHECK(in_metres->breaks()[6] == metres(6));
}

TEST_CASE("the first limit that cannot be right is named, and why",
          "[view][limits]") {
  const auto problem = [](std::size_t at, Why why) {
    return std::unexpected{view::LimitProblem{.at = at, .why = why}};
  };
  CHECK(view::classes_of(typed(3, "high", std::nullopt)) ==
        problem(3, Why::no_number));
  CHECK(view::classes_of(typed(0, "", std::nullopt)) ==
        problem(0, Why::no_number));
  CHECK(view::classes_of(typed(6, "10001", 10'001)) ==
        problem(6, Why::too_large));
  // 10001 ft are 3048 m.
  CHECK(view::classes_of(typed(6, "10001", 10'001, core::MarkUnit::foot)));
  CHECK(view::classes_of(typed(2, "-1.2", -1.2)) ==
        problem(2, Why::not_rising));
  // Too low is as wrong as too high, at the one after it.
  CHECK(view::classes_of(typed(2, "0.7", 0.7)) == problem(3, Why::not_rising));
  // Equal does not rise.
  CHECK(view::classes_of(typed(1, "-1.5", -1.5)) ==
        problem(1, Why::not_rising));

  // No height, before an order that is wrong further down.
  view::ClassLimits both = typed(1, "-9", -9);
  both.limits.at(5) = view::TypedLimit{.text = "x", .number = std::nullopt};
  CHECK(view::classes_of(both) == problem(5, Why::no_number));
}

TEST_CASE("the breaks have as few decimals as keep them right",
          "[view][limits]") {
  using core::ErrorClasses;
  using core::LengthUnit;
  const auto decimals = [](const ErrorClasses& classes, LengthUnit unit) {
    return view::break_decimals(classes, unit);
  };
  CHECK(decimals(ErrorClasses::meters_default(), LengthUnit::meter) == 1);
  CHECK(decimals(ErrorClasses::feet_default(), LengthUnit::foot) == 1);
  CHECK(decimals(ErrorClasses::meters_default(), LengthUnit::foot) == 2);
  CHECK(decimals(ErrorClasses::feet_default(), LengthUnit::meter) == 2);
  // -0.2, -0.1, 0.05: two.
  CHECK(decimals(edited(), LengthUnit::meter) == 2);
  // Apart by a millimetre, right at two decimals and yet the same there.
  const auto close =
      ErrorClasses::make({metres(-1), metres(0), metres(0.001), metres(0.002),
                          metres(0.003), metres(1), metres(2)})
          .value();
  CHECK(decimals(close, LengthUnit::meter) == 3);
  const auto closest =
      ErrorClasses::make({metres(0), metres(1e-9), metres(2e-9), metres(3e-9),
                          metres(4e-9), metres(5e-9), metres(6e-9)})
          .value();
  CHECK(decimals(closest, LengthUnit::meter) == 9);
}
