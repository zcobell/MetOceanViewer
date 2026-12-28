// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::fly_out (docs/gui-design.md section 5.5, decision 154): for every
// number of stations, places in the room and sizes of it, no two discs touch
// and everything lies in the room; and the few cases the drawings show.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/fly_out.hpp"

namespace {

namespace view = mov::view;
namespace size = mov::view::fly_out_size;
using Catch::Matchers::WithinAbs;
using view::FlyOut;
using view::FlyOutSpot;
using view::LabelSide;
using view::ScreenEdges;
using view::ScreenPoint;

constexpr double tiny = 1e-6;

view::ScreenRect room(ScreenEdges edges) {
  const auto made = view::ScreenRect::make(edges);
  REQUIRE(made.has_value());
  return *made;
}

/// The free map of a 1280 x 800 window with Details open, about.
const ScreenEdges usual{.left = 80, .top = 70, .right = 690, .bottom = 770};

bool inside(const ScreenEdges& inner, const ScreenEdges& outer) {
  return inner.left >= outer.left - tiny and inner.top >= outer.top - tiny and
         inner.right <= outer.right + tiny and
         inner.bottom <= outer.bottom + tiny;
}
bool overlap(const ScreenEdges& a, const ScreenEdges& b) {
  return a.left < b.right - tiny and b.left < a.right - tiny and
         a.top < b.bottom - tiny and b.top < a.bottom - tiny;
}

ScreenEdges disc_box(const FlyOut& f, const FlyOutSpot& spot) {
  return {.left = spot.center.x - f.disc_radius,
          .top = spot.center.y - f.disc_radius,
          .right = spot.center.x + f.disc_radius,
          .bottom = spot.center.y + f.disc_radius};
}
/// The label at its widest.
ScreenEdges label_box(const FlyOut& f, const FlyOutSpot& spot) {
  const double inner = f.disc_radius + size::label_gap;
  const bool left = spot.side == LabelSide::left;
  return {.left = left ? spot.center.x - inner - f.left_label
                       : spot.center.x + inner,
          .top = spot.center.y - (size::label_height / 2),
          .right = left ? spot.center.x - inner
                        : spot.center.x + inner + f.right_label,
          .bottom = spot.center.y + (size::label_height / 2)};
}

double apart(ScreenPoint a, ScreenPoint b) {
  return std::hypot(a.x - b.x, a.y - b.y);
}

/// What holds of every fly-out.
void check_sound(const FlyOut& f, std::size_t count, const ScreenEdges& in) {
  REQUIRE(f.spots.size() == count);
  CHECK(f.disc_radius >= 9.0 - tiny);
  for (std::size_t i = 0; i < count; ++i) {
    CHECK(inside(disc_box(f, f.spots[i]), in));
    CHECK(apart(f.spots[i].center, f.middle) + f.disc_radius <= f.reach + tiny);
    for (std::size_t j = i + 1; j < count; ++j) {
      CHECK(apart(f.spots[i].center, f.spots[j].center) >
            2 * f.disc_radius + 1);
    }
  }
  if (not f.labelled) {
    CHECK(f.caption_top + size::label_height <= in.bottom + tiny);
    CHECK(f.caption_top >= f.middle.y + f.reach);
    return;
  }
  CHECK(f.left_label >= size::label_least - tiny);
  CHECK(f.right_label >= size::label_least - tiny);
  for (std::size_t i = 0; i < count; ++i) {
    const ScreenEdges label = label_box(f, f.spots[i]);
    CHECK(inside(label, in));
    for (std::size_t j = 0; j < count; ++j) {
      CHECK_FALSE(overlap(label, disc_box(f, f.spots[j])));
      CHECK((i == j or not overlap(label, label_box(f, f.spots[j]))));
    }
  }
}

}  // namespace

TEST_CASE("fly_out: every number of stations, anywhere in the room",
          "[view][fly_out]") {
  const view::ScreenRect in = room(usual);
  for (std::size_t count = 2; count <= 120; ++count) {
    for (const ScreenPoint at :
         {ScreenPoint{.x = 400, .y = 400}, ScreenPoint{.x = 81, .y = 71},
          ScreenPoint{.x = 689, .y = 769}, ScreenPoint{.x = 1200, .y = 300}}) {
      INFO(count << " stations at " << at.x << ", " << at.y);
      const std::optional<FlyOut> f = view::fly_out(count, at, in);
      REQUIRE(f.has_value());
      check_sound(*f, count, usual);
      CHECK(f->labelled == (count <= 5));
    }
  }
}

TEST_CASE("fly_out: the discs stand round the point where they fit",
          "[view][fly_out]") {
  const ScreenPoint at{.x = 400, .y = 400};
  for (const std::size_t count : {2U, 5U, 13U, 36U}) {
    const auto f = view::fly_out(count, at, room(usual));
    REQUIRE(f.has_value());
    CHECK(f->middle == at);
    CHECK(f->disc_radius == size::disc);
  }
}

TEST_CASE("fly_out: two stand above the point, left and right",
          "[view][fly_out]") {
  const auto f = view::fly_out(2, ScreenPoint{.x = 400, .y = 400}, room(usual));
  REQUIRE(f.has_value());
  CHECK(f->spots[0].side == LabelSide::left);
  CHECK(f->spots[1].side == LabelSide::right);
  CHECK(f->spots[0].center.x < 400 - 30);
  CHECK(f->spots[1].center.x > 400 + 30);
  CHECK(f->spots[0].center.y < 400 - 20);
  CHECK_THAT(f->spots[1].center.y, WithinAbs(f->spots[0].center.y, tiny));
}

TEST_CASE("fly_out: the stations go clockwise", "[view][fly_out]") {
  const ScreenPoint at{.x = 400, .y = 400};
  // Clockwise from straight up, in [0, 2 pi).
  const auto turn = [at](const FlyOutSpot& spot) {
    const double angle = std::atan2(spot.center.x - at.x, at.y - spot.center.y);
    return angle < -tiny ? angle + (2 * std::numbers::pi) : angle;
  };
  for (const std::size_t count : {6U, 13U, 14U}) {
    const auto f = view::fly_out(count, at, room(usual));
    REQUIRE(f.has_value());
    CHECK(std::ranges::is_sorted(f->spots, {}, turn));
  }
  // The labelled ones begin at the upper left, the last quarter of the turn.
  for (const std::size_t count : {2U, 3U, 4U, 5U}) {
    const auto f = view::fly_out(count, at, room(usual));
    REQUIRE(f.has_value());
    CHECK(turn(f->spots.front()) > std::numbers::pi);
    CHECK(std::ranges::is_sorted(f->spots | std::views::drop(1), {}, turn));
    CHECK(turn(f->spots.front()) >= turn(f->spots.back()));
  }
}

TEST_CASE("fly_out: many stand in rings, the inner one first",
          "[view][fly_out]") {
  const ScreenPoint at{.x = 400, .y = 400};
  const auto f = view::fly_out(36, at, room(usual));
  REQUIRE(f.has_value());
  std::vector<double> radii = mov::core::to_vector(
      f->spots | std::views::transform([at](const auto& s) {
        return std::round(apart(s.center, at));
      }));
  CHECK(std::ranges::is_sorted(radii));
  const auto [first, last] = std::ranges::unique(radii);
  radii.erase(first, last);
  CHECK(radii == std::vector<double>{56, 88, 120});
}

TEST_CASE("fly_out: a small room", "[view][fly_out]") {
  const ScreenPoint at{.x = 200, .y = 200};
  // Too narrow for names: rings, and a caption.
  const ScreenEdges narrow{.left = 100, .top = 60, .right = 400, .bottom = 500};
  const auto few = view::fly_out(3, at, room(narrow));
  REQUIRE(few.has_value());
  CHECK_FALSE(few->labelled);
  check_sound(*few, 3, narrow);
  // Many shrink, to a point.
  const auto many = view::fly_out(70, at, room(narrow));
  REQUIRE(many.has_value());
  CHECK(many->disc_radius < size::disc);
  check_sound(*many, 70, narrow);
  CHECK_FALSE(view::fly_out(300, at, room(narrow)));
  CHECK_FALSE(view::fly_out(
      2, at, room({.left = 0, .top = 0, .right = 60, .bottom = 60})));
  // One station does not fly out, nor none.
  CHECK_FALSE(view::fly_out(1, at, room(usual)));
  CHECK_FALSE(view::fly_out(0, at, room(usual)));
}
