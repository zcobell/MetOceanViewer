// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The marker radius tables and their interpolation (mov/view/marker.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <ranges>

#include "mov/core/hwm.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/view_scale.hpp"

namespace {

namespace view = mov::view;
using view::MarkerKind;

constexpr view::Pixels px(double v) { return *view::Pixels::make(v); }
constexpr view::StyleZoom z(double v) { return *view::StyleZoom::make(v); }

}  // namespace

TEST_CASE("every radius table is monotone", "[view][marker]") {
  for (const MarkerKind kind : view::every_marker_kind) {
    const auto stops = view::radius_stops(kind);
    CHECK(view::is_radius_table(stops));
  }
  STATIC_REQUIRE(std::ranges::all_of(view::every_marker_kind, [](MarkerKind k) {
    return view::is_radius_table(view::radius_stops(k));
  }));
  // Interpolated, the radius never shrinks as the zoom grows.
  STATIC_REQUIRE(std::ranges::all_of(view::every_marker_kind, [](MarkerKind k) {
    const auto at = [k](int tenths) {
      return view::marker_radius(k, z(tenths / 10.0));
    };
    return std::ranges::all_of(std::views::iota(-20, 240),
                               [&](int t) { return at(t) <= at(t + 1); });
  }));
}

TEST_CASE("is_radius_table refuses a table that is not", "[view][marker]") {
  using view::RadiusStop;
  constexpr auto stop = [](double zoom, double radius) {
    return RadiusStop{.zoom = z(zoom), .radius = px(radius)};
  };
  STATIC_REQUIRE(not view::is_radius_table({}));
  constexpr std::array one{stop(4, 3)};
  STATIC_REQUIRE(view::is_radius_table(one));
  constexpr std::array same_zoom{stop(4, 3), stop(4, 4)};
  STATIC_REQUIRE(not view::is_radius_table(same_zoom));
  constexpr std::array zoom_back{stop(4, 3), stop(2, 4)};
  STATIC_REQUIRE(not view::is_radius_table(zoom_back));
  constexpr std::array shrinking{stop(2, 4), stop(4, 3)};
  STATIC_REQUIRE(not view::is_radius_table(shrinking));
  constexpr std::array flat{stop(2, 4), stop(4, 4)};
  STATIC_REQUIRE(view::is_radius_table(flat));
}

TEST_CASE("marker_radius interpolates the table linearly", "[view][marker]") {
  // The gauge table: 2.5 px at zoom 0, 3.5 at 4, 5 at 8, 9 at 9, 11 at 12,
  // 12 at 16.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(0)) == px(2.5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(6)) == px(4.25));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(8)) == px(5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(8.5)) == px(7));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(14)) == px(11.5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(16)) == px(12));
  // Held outside the stops.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(-2)) == px(2.5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(22)) == px(12));
  // The approved mockup's 22 px marker, stroke included, at zoom 12.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::gauge, z(12)) == px(11));
  // Each kind has its own table.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::prediction, z(8)) == px(4));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::project, z(8)) == px(5.5));
  STATIC_REQUIRE(view::radius_stops(MarkerKind::project).back().radius ==
                 px(9.5));
  // A prediction ring is drawn smaller than a gauge at every zoom.
  STATIC_REQUIRE(std::ranges::all_of(std::views::iota(0, 17), [](int zoom) {
    return view::marker_radius(MarkerKind::prediction, z(zoom)) <
           view::marker_radius(MarkerKind::gauge, z(zoom));
  }));
}

TEST_CASE("marker_radius stays between the stops it interpolates",
          "[view][marker]") {
  // std::lerp is exact at the ends and monotonic between them.
  STATIC_REQUIRE(std::ranges::all_of(view::every_marker_kind, [](MarkerKind k) {
    const auto stops = view::radius_stops(k);
    return std::ranges::all_of(std::views::iota(0, 160), [&](int tenths) {
      const view::Pixels r = view::marker_radius(k, z(tenths / 10.0));
      return stops.front().radius <= r and r <= stops.back().radius;
    });
  }));
}

TEST_CASE("each ring of a nest is a step wider", "[view][marker]") {
  constexpr view::RingStep first = view::RingStep::all[0];
  constexpr view::RingStep second = view::RingStep::all[1];
  constexpr view::RingStep third = view::RingStep::all[2];
  STATIC_REQUIRE(view::project_radius(z(8), first) ==
                 view::marker_radius(MarkerKind::project, z(8)));
  STATIC_REQUIRE(view::project_radius(z(8), second) == px(8.5));
  STATIC_REQUIRE(view::project_radius(z(8), third) == px(11.5));
  // By the same at every zoom, so the rings never meet.
  STATIC_REQUIRE(view::project_radius(z(16), third) == px(15.5));
  STATIC_REQUIRE(view::RingStep::make(0) == view::RingStep{});
  STATIC_REQUIRE(not view::RingStep::make(view::RingStep::count));
}

TEST_CASE("a mark grows with its class's distance from the middle",
          "[view][marker]") {
  using mov::core::HwmCategory;
  STATIC_REQUIRE(view::steps_from_middle(HwmCategory::bin0) == 3);
  STATIC_REQUIRE(view::steps_from_middle(HwmCategory::bin3) == 0);
  STATIC_REQUIRE(view::steps_from_middle(HwmCategory::bin4) == 0);
  STATIC_REQUIRE(view::steps_from_middle(HwmCategory::bin7) == 3);
  STATIC_REQUIRE(view::steps_from_middle(HwmCategory::dry) == 0);
  // A key's discs have the map's proportions, the largest filling its place.
  STATIC_REQUIRE(view::mark_size_share(HwmCategory::bin7) == 1.0);
  STATIC_REQUIRE(
      std::ranges::all_of(mov::core::every_hwm_category, [](HwmCategory c) {
        const double drawn =
            view::mark_radius(c, z(12)).value() /
            view::mark_radius(HwmCategory::bin7, z(12)).value();
        const double off = view::mark_size_share(c) - drawn;
        return off < 1e-12 and off > -1e-12;
      }));
  // Never so large that a label 24 px away touches the ring about it.
  STATIC_REQUIRE(view::mark_radius(HwmCategory::bin7, z(20)) <= px(12));
  // Neighbors differ by a pixel where a disc is large enough to be read.
  STATIC_REQUIRE(std::ranges::all_of(std::views::iota(80, 200), [](int tenths) {
    const auto at = [tenths](HwmCategory c) {
      return view::mark_radius(c, z(tenths / 10.0)).value();
    };
    return at(HwmCategory::bin5) - at(HwmCategory::bin4) >= 0.999 and
           at(HwmCategory::bin6) - at(HwmCategory::bin5) >= 0.999 and
           at(HwmCategory::bin7) - at(HwmCategory::bin6) >= 0.999;
  }));
}
