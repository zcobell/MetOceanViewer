// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/fly_out.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numbers>
#include <numeric>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/view/camera_view.hpp"

namespace mov::view {

namespace {

namespace size = fly_out_size;

/// A disc's place about the middle: its direction clockwise from the top, and
/// how far out.
struct Polar {
  double angle;
  double radius;
};

[[nodiscard]] ScreenPoint place_of(Polar p, ScreenPoint middle, double scale) {
  return {.x = middle.x + (scale * p.radius * std::sin(p.angle)),
          .y = middle.y - (scale * p.radius * std::cos(p.angle))};
}

/// The discs of one side of a labelled fly-out, from its top down: one stands
/// above the point's level, more spread evenly from the upper to the lower
/// diagonal.
[[nodiscard]] std::vector<double> side_angles(std::size_t count) {
  constexpr double degree = std::numbers::pi / 180.0;
  if (count == 1) {
    return {52.0 * degree};
  }
  return core::to_vector(std::views::iota(std::size_t{0}, count) |
                         std::views::transform([count](std::size_t i) {
                           return std::lerp(
                                      40.0, 140.0,
                                      static_cast<double>(i) /
                                          static_cast<double>(count - 1)) *
                                  degree;
                         }));
}

/// The labelled discs' places, clockwise from the upper left: the first on the
/// left, the right side downward, and the left side's others upward.
[[nodiscard]] std::vector<Polar> labelled_places(std::size_t count) {
  std::vector<double> left = side_angles(count / 2);
  std::vector<double> angles{-left.front()};
  std::ranges::copy(side_angles(count - left.size()),
                    std::back_inserter(angles));
  std::ranges::transform(left | std::views::drop(1) | std::views::reverse,
                         std::back_inserter(angles), std::negate{});
  return core::to_vector(angles | std::views::transform([](double angle) {
                           return Polar{.angle = angle, .radius = size::few};
                         }));
}

/// How many discs a ring of `radius` holds, `spacing` apart.
[[nodiscard]] std::size_t ring_capacity(double radius) {
  return static_cast<std::size_t>(
      std::floor(std::numbers::pi / std::asin(size::spacing / (2 * radius))));
}

/// `count` discs evenly round one ring, from its top.
[[nodiscard]] auto ring(std::size_t count, double radius) {
  return std::views::iota(std::size_t{0}, count) |
         std::views::transform([count, radius](std::size_t i) {
           return Polar{.angle = 2.0 * std::numbers::pi *
                                 static_cast<double>(i) /
                                 static_cast<double>(count),
                        .radius = radius};
         });
}

/// The places of discs with no labels: one ring that grows with their number,
/// then rings `spacing` apart, each with its share of the discs.
[[nodiscard]] std::vector<Polar> ringed_places(std::size_t count) {
  if (count <= size::one_ring) {
    const double needed =
        size::spacing /
        (2 * std::sin(std::numbers::pi / static_cast<double>(count)));
    return core::to_vector(ring(count, std::max(size::few, needed)));
  }
  const auto radius_of = [](std::size_t i) {
    return size::first_ring + (size::spacing * static_cast<double>(i));
  };
  // The capacity up to and with each ring, until all have a place.
  std::vector<std::size_t> held{0};
  while (held.back() < count) {
    held.push_back(held.back() + ring_capacity(radius_of(held.size() - 1)));
  }
  // The share of the discs up to and with each ring: never more than it holds.
  const std::vector<std::size_t> placed =
      core::to_vector(held | std::views::transform([&](std::size_t h) {
                        return count * h / held.back();
                      }));
  // A loop: each ring adds its discs.
  std::vector<Polar> places;
  places.reserve(count);
  for (std::size_t i = 0; i + 1 < placed.size(); ++i) {
    std::ranges::copy(ring(placed[i + 1] - placed[i], radius_of(i)),
                      std::back_inserter(places));
  }
  return places;
}

/// How far what surrounds the middle reaches from it, each way.
struct Extent {
  double side;
  double up;
  double down;
};

[[nodiscard]] double width_of(const ScreenEdges& e) { return e.right - e.left; }
[[nodiscard]] double height_of(const ScreenEdges& e) {
  return e.bottom - e.top;
}

/// The middle nearest `at` that keeps `extent` in `e`, which is large enough.
[[nodiscard]] ScreenPoint middle_near(ScreenPoint at, const ScreenEdges& e,
                                      const Extent& extent) {
  const auto kept = [](double value, double low, double high) {
    return std::clamp(value, low, std::max(low, high));
  };
  return {.x = kept(at.x, e.left + extent.side, e.right - extent.side),
          .y = kept(at.y, e.top + extent.up, e.bottom - extent.down)};
}

[[nodiscard]] std::vector<FlyOutSpot> spots_of(const std::vector<Polar>& places,
                                               ScreenPoint middle,
                                               double scale) {
  return core::to_vector(
      places | std::views::transform([middle, scale](Polar p) {
        const ScreenPoint center = place_of(p, middle, scale);
        return FlyOutSpot{
            .center = center,
            .side = center.x < middle.x ? LabelSide::left : LabelSide::right};
      }));
}

/// The fly-out with a name beside each disc; nullopt where the room is too
/// small for one.
[[nodiscard]] std::optional<FlyOut> labelled_fly_out(std::size_t count,
                                                     ScreenPoint at,
                                                     const ScreenEdges& room) {
  const double beside = size::few + size::disc + size::label_gap;
  const double reach = size::few + size::disc;
  const Extent extent{
      .side = beside + size::label_least, .up = reach, .down = reach};
  if (width_of(room) < 2 * extent.side or height_of(room) < 2 * reach) {
    return std::nullopt;
  }
  const ScreenPoint middle = middle_near(at, room, extent);
  return FlyOut{
      .middle = middle,
      .reach = reach,
      .disc_radius = size::disc,
      .spots = spots_of(labelled_places(count), middle, 1.0),
      .labelled = true,
      .left_label = std::min(size::label_most, middle.x - beside - room.left),
      .right_label = std::min(size::label_most, room.right - middle.x - beside),
      .caption_top = middle.y + reach + size::caption_gap};
}

[[nodiscard]] std::optional<FlyOut> ringed_fly_out(std::size_t count,
                                                   ScreenPoint at,
                                                   const ScreenEdges& room) {
  const std::vector<Polar> places = ringed_places(count);
  const double full =
      std::ranges::max(places, {}, &Polar::radius).radius + size::disc;
  const double caption = size::caption_gap + size::label_height;
  const double scale = std::min({1.0, width_of(room) / (2 * full),
                                 (height_of(room) - caption) / (2 * full)});
  if (scale < size::least_scale) {
    return std::nullopt;
  }
  const double reach = scale * full;
  const ScreenPoint middle = middle_near(
      at, room, {.side = reach, .up = reach, .down = reach + caption});
  return FlyOut{.middle = middle,
                .reach = reach,
                .disc_radius = scale * size::disc,
                .spots = spots_of(places, middle, scale),
                .labelled = false,
                .left_label = 0.0,
                .right_label = 0.0,
                .caption_top = middle.y + reach + size::caption_gap};
}

}  // namespace

std::optional<FlyOut> fly_out(std::size_t count, ScreenPoint at,
                              const ScreenRect& room) {
  if (count < 2) {
    return std::nullopt;
  }
  if (count <= size::labelled) {
    if (auto labelled = labelled_fly_out(count, at, room.edges())) {
      return labelled;
    }
  }
  return ringed_fly_out(count, at, room.edges());
}

}  // namespace mov::view
