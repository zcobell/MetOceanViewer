// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's scale bar (mov/view/scale_bar.hpp; docs/gui-design.md §5.6):
// the round distance and its length at several zooms in both unit
// systems, the change of unit below 1 km (1 mi), and the spans it refuses.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>

#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/scale_bar.hpp"
#include "view_test_support.hpp"

namespace {

using mov::core::Length;
using mov::core::LengthUnit;
using mov::core::UnitSystem;
using mov::test::view::px;
using mov::view::scale_bar;
using mov::view::ScaleUnit;

/// The ground distance across 100 px at `latitude` degrees on a Web
/// Mercator map at MapLibre style zoom `zoom` (the world 512 * 2^zoom px
/// wide; Qt Location's zoom level is one more): what the map's
/// toCoordinate and distanceTo give the scale bar.
Length span_at(double zoom, double latitude) {
  constexpr double equator_m = 40'075'016.686;
  const double cos_lat = std::cos(latitude * std::numbers::pi / 180.0);
  return Length::in(equator_m * cos_lat / (512.0 * std::exp2(zoom)) * 100.0,
                    LengthUnit::meter);
}

struct Expected {
  std::int64_t value;
  ScaleUnit unit;
};

void check_bar(Length span, UnitSystem units, Expected expected) {
  const auto made = scale_bar(span, px(100), units);
  REQUIRE(made.has_value());
  // REQUIREd above; the fallback is never taken.
  const mov::view::ScaleBar bar = made.value_or(mov::view::ScaleBar{
      .value = 0, .unit = ScaleUnit::meter, .length = px(0)});
  CHECK(bar.value == expected.value);
  CHECK(bar.unit == expected.unit);
  // The bar is the distance's share of the 100 px measured.
  const LengthUnit unit = [&] {
    switch (expected.unit) {
      case ScaleUnit::meter:
        return LengthUnit::meter;
      case ScaleUnit::kilometer:
        return LengthUnit::kilometer;
      case ScaleUnit::foot:
        return LengthUnit::foot;
      case ScaleUnit::mile:
        break;
    }
    return LengthUnit::statute_mile;
  }();
  const double share =
      Length::in(static_cast<double>(expected.value), unit) / span;
  CHECK(bar.length.value() == Catch::Approx(100.0 * share));
  CHECK(bar.length.value() <= 100.0);
  // A round value is never less than a fifth of the room (5 -> 10 is the
  // largest gap between round values, 1 -> 2 halves it).
  CHECK(bar.length.value() > 100.0 / 2.5 - 1e-9);
}

}  // namespace

TEST_CASE("the scale bar at several zooms, metric", "[view][scale_bar]") {
  // The world at the equator: 7,827 km across 100 px.
  check_bar(span_at(0, 0), UnitSystem::metric,
            {.value = 5000, .unit = ScaleUnit::kilometer});
  // The app's first view, the Gulf and Atlantic coasts: 378 km.
  check_bar(span_at(4.1, 34), UnitSystem::metric,
            {.value = 200, .unit = ScaleUnit::kilometer});
  // A bay at style zoom 8 (the markers' dots), Pensacola's latitude: 26 km.
  check_bar(span_at(8, 30), UnitSystem::metric,
            {.value = 20, .unit = ScaleUnit::kilometer});
  // A harbor: 1.65 km.
  check_bar(span_at(12, 30), UnitSystem::metric,
            {.value = 1, .unit = ScaleUnit::kilometer});
  // A pier, below 1 km: meters, 103 m.
  check_bar(span_at(16, 30), UnitSystem::metric,
            {.value = 100, .unit = ScaleUnit::meter});
  // Near the map's deepest zoom: 7.96 m.
  check_bar(span_at(19.7, 30), UnitSystem::metric,
            {.value = 5, .unit = ScaleUnit::meter});
}

TEST_CASE("the scale bar at several zooms, English", "[view][scale_bar]") {
  check_bar(span_at(0, 0), UnitSystem::english,
            {.value = 2000, .unit = ScaleUnit::mile});
  check_bar(span_at(4.1, 34), UnitSystem::english,
            {.value = 200, .unit = ScaleUnit::mile});
  check_bar(span_at(8, 30), UnitSystem::english,
            {.value = 10, .unit = ScaleUnit::mile});
  check_bar(span_at(12, 30), UnitSystem::english,
            {.value = 1, .unit = ScaleUnit::mile});
  // Below 1 mi: feet, 339 ft and 26 ft.
  check_bar(span_at(16, 30), UnitSystem::english,
            {.value = 200, .unit = ScaleUnit::foot});
  check_bar(span_at(19.7, 30), UnitSystem::english,
            {.value = 20, .unit = ScaleUnit::foot});
}

TEST_CASE("the scale bar's round values", "[view][scale_bar]") {
  const auto km = [](double count) {
    return Length::in(count, LengthUnit::kilometer);
  };
  // 1, 2 and 5 times a power of 10, the largest that fits.
  check_bar(km(1), UnitSystem::metric,
            {.value = 1, .unit = ScaleUnit::kilometer});
  check_bar(km(1.99), UnitSystem::metric,
            {.value = 1, .unit = ScaleUnit::kilometer});
  check_bar(km(2), UnitSystem::metric,
            {.value = 2, .unit = ScaleUnit::kilometer});
  check_bar(km(4.99), UnitSystem::metric,
            {.value = 2, .unit = ScaleUnit::kilometer});
  check_bar(km(5), UnitSystem::metric,
            {.value = 5, .unit = ScaleUnit::kilometer});
  check_bar(km(9.99), UnitSystem::metric,
            {.value = 5, .unit = ScaleUnit::kilometer});
  check_bar(km(10), UnitSystem::metric,
            {.value = 10, .unit = ScaleUnit::kilometer});
  check_bar(km(10'000), UnitSystem::metric,
            {.value = 10'000, .unit = ScaleUnit::kilometer});
  // Just short of 1 km: meters.
  check_bar(km(0.999), UnitSystem::metric,
            {.value = 500, .unit = ScaleUnit::meter});
  check_bar(Length::in(5279, LengthUnit::foot), UnitSystem::english,
            {.value = 5000, .unit = ScaleUnit::foot});
  check_bar(Length::in(1, LengthUnit::statute_mile), UnitSystem::english,
            {.value = 1, .unit = ScaleUnit::mile});

  // The bar fills the room when the span is round.
  const auto exact = scale_bar(km(50), px(143), UnitSystem::metric);
  CHECK((exact.has_value() and exact->length.value() == Catch::Approx(143.0)));
}

TEST_CASE("the scale bar's labels", "[view][scale_bar]") {
  const auto label_of = [](Length span, UnitSystem units) {
    const auto bar = scale_bar(span, px(100), units);
    REQUIRE(bar.has_value());
    return mov::view::label(*bar);
  };
  CHECK(label_of(span_at(4.1, 34), UnitSystem::metric) == "200 km");
  CHECK(label_of(span_at(16, 30), UnitSystem::metric) == "100 m");
  CHECK(label_of(span_at(8, 30), UnitSystem::english) == "10 mi");
  CHECK(label_of(span_at(16, 30), UnitSystem::english) == "200 ft");
}

TEST_CASE("no scale bar for a span that is not a distance",
          "[view][scale_bar]") {
  const auto none = [](Length span, UnitSystem units) {
    return not scale_bar(span, px(100), units).has_value();
  };
  for (const UnitSystem units : {UnitSystem::metric, UnitSystem::english}) {
    CHECK(none(Length::in(0, LengthUnit::meter), units));
    CHECK(none(Length::in(-5, LengthUnit::kilometer), units));
    CHECK(none(
        Length::in(std::numeric_limits<double>::quiet_NaN(), LengthUnit::meter),
        units));
    CHECK(none(
        Length::in(std::numeric_limits<double>::infinity(), LengthUnit::meter),
        units));
    // Longer than the Earth's circumference.
    CHECK(none(Length::in(50'000, LengthUnit::kilometer), units));
    // No room for a bar.
    CHECK(not scale_bar(Length::in(5, LengthUnit::kilometer), px(0), units)
                  .has_value());
  }
  // Shorter than the small unit: no bar.
  CHECK(none(Length::in(0.9, LengthUnit::meter), UnitSystem::metric));
  CHECK(none(Length::in(0.9, LengthUnit::foot), UnitSystem::english));
  // 0.9 m is more than 1 ft.
  check_bar(Length::in(0.9, LengthUnit::meter), UnitSystem::english,
            {.value = 2, .unit = ScaleUnit::foot});
}
