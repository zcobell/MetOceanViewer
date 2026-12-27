// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::core {

/// A point a PointIndex query found: its position in the span the index was
/// built from, and its distance from the query point.
struct Neighbor {
  std::uint32_t index;
  MercatorDistance distance;
  friend constexpr bool operator==(const Neighbor&, const Neighbor&) = default;
};

/// A static spatial index over points on the normalized Web Mercator plane
/// (docs/gui-design.md section 5.3): a flat k-d tree in KDBush's layout. The
/// points are permuted so each subtree is a contiguous range, split at its
/// median on alternating axes (x first), with leaves of at most leaf_size
/// points; the index keeps that permutation and the points, 20 bytes a point,
/// and nothing per node (building holds about 44 bytes a point at its peak).
/// Building takes O(n log n) expected time (nth_element is linear on
/// average). Queries allocate nothing: a box query takes O(sqrt(n) + k) for
/// k points reported, and a nearest query O(log n + t) on average, where t
/// counts the points at exactly the best distance.
///
/// Queries name points by their position in the span given to build. Every
/// distance is measured on the plane the shorter way round in x
/// (distance_in_mercator), so a query beside the antimeridian finds points on
/// the other side of it. A default-constructed index is empty.
class PointIndex {
 public:
  /// The most points in a leaf, which is scanned rather than split.
  static constexpr std::size_t leaf_size = 64;
  /// The most points an index holds: positions are 32-bit.
  static constexpr std::size_t max_size =
      std::numeric_limits<std::uint32_t>::max();

  constexpr PointIndex() noexcept = default;

  /// The index of `points`, each projected with to_mercator. Throws
  /// std::length_error past max_size, as a vector does past its max_size.
  [[nodiscard]] static PointIndex build(std::span<const Location> points);

  /// The index of points already on the Mercator plane. Throws
  /// std::length_error past max_size.
  [[nodiscard]] static constexpr PointIndex build(
      std::span<const MercatorPoint> points);

  [[nodiscard]] constexpr std::size_t size() const noexcept {
    return ids_.size();
  }
  [[nodiscard]] constexpr bool empty() const noexcept { return ids_.empty(); }

  /// Calls `f(index)` once for each point in `box` (closed; split at the
  /// antimeridian when it crosses it), in no particular order.
  template <class F>
    requires std::invocable<F&, std::uint32_t>
  constexpr void for_each_in(const MercatorBox& box, F f) const;

  /// Calls `f(neighbor)` once for each point whose distance from `center` is
  /// at most `radius` (compared as squares), in no particular order.
  template <class F>
    requires std::invocable<F&, Neighbor>
  constexpr void for_each_within(MercatorPoint center, MercatorDistance radius,
                                 F f) const;

  /// The point nearest `center` at a distance of at most `radius`, or nullopt
  /// when there is none. Of equally near points, the lowest index wins.
  [[nodiscard]] constexpr std::optional<Neighbor> nearest_in_mercator(
      MercatorPoint center, MercatorDistance radius) const;

  /// The nearest point for which `accept(index)` holds, at a distance of at
  /// most `radius`; nullopt when there is none. Of equally near accepted
  /// points, the lowest index wins. The same branch and bound as the
  /// unfiltered query, on squared distances: a rejected point never
  /// narrows the reach, so a predicate that rejects most points costs up
  /// to a for_each_within over the radius, never more. `accept` is called
  /// at most once per point within the radius.
  template <class Accept>
    requires std::predicate<Accept&, std::uint32_t>
  [[nodiscard]] constexpr std::optional<Neighbor> nearest_in_mercator(
      MercatorPoint center, MercatorDistance radius, Accept accept) const;

  /// Equal if and only if built from equal sequences of points: the
  /// permutation and the permuted points together recover the input.
  friend constexpr bool operator==(const PointIndex&,
                                   const PointIndex&) = default;

 private:
  enum class Axis : std::uint8_t { x, y };

  struct Entry {
    MercatorPoint point;
    std::uint32_t id;
  };

  // The closed rectangle that holds a subtree's points; it never wraps.
  struct Bounds {
    double x0;
    double x1;
    double y0;
    double y1;
  };

  // A subtree: the points in [first, last), split on `axis`, inside `bounds`.
  // 56 bytes; descend takes it by value (see there).
  struct Node {
    std::size_t first;
    std::size_t last;
    Axis axis;
    Bounds bounds;
  };

  template <class Points, class Project>
  [[nodiscard]] static constexpr std::vector<Entry> entries_of(
      const Points& points, Project project) {
    if (points.size() > max_size) {
      throw std::length_error{"PointIndex: more than 2^32 - 1 points"};
    }
    return to_vector(
        std::views::iota(std::uint32_t{0},
                         static_cast<std::uint32_t>(points.size())) |
        std::views::transform([&points, &project](std::uint32_t id) {
          return Entry{.point = std::invoke(project, points[id]), .id = id};
        }));
  }

  [[nodiscard]] static constexpr PointIndex from_entries(
      std::vector<Entry> entries) {
    split(entries, Axis::x);
    PointIndex index;
    index.ids_ = to_vector(entries | std::views::transform(&Entry::id));
    index.points_ = to_vector(entries | std::views::transform(&Entry::point));
    return index;
  }

  [[nodiscard]] static constexpr Axis other(Axis axis) noexcept {
    return axis == Axis::x ? Axis::y : Axis::x;
  }

  [[nodiscard]] static constexpr double coordinate(MercatorPoint p,
                                                   Axis axis) noexcept {
    return axis == Axis::x ? p.x() : p.y();
  }

  // split and descend agree on these two, so the walk finds the tree the
  // build made.
  [[nodiscard]] static constexpr bool is_leaf(std::size_t n) noexcept {
    return n <= leaf_size;
  }
  // The median of a range of n points that is not a leaf.
  [[nodiscard]] static constexpr std::size_t median_offset(
      std::size_t n) noexcept {
    return n / 2;
  }

  // Puts the median of `range` on `axis` at its median offset, the points
  // not after it before it and those not before it after it, and recurses
  // into both halves on the other axis.
  static constexpr void split(std::span<Entry> range, Axis axis) {
    if (is_leaf(range.size())) {
      return;
    }
    const std::size_t mid = median_offset(range.size());
    std::ranges::nth_element(
        range, range.begin() + static_cast<std::ptrdiff_t>(mid), std::less{},
        [axis](const Entry& e) { return coordinate(e.point, axis); });
    split(range.first(mid), other(axis));
    split(range.subspan(mid + 1), other(axis));
  }

  [[nodiscard]] constexpr Node root() const noexcept {
    return Node{.first = 0,
                .last = points_.size(),
                .axis = Axis::x,
                .bounds = Bounds{.x0 = 0.0, .x1 = 1.0, .y0 = 0.0, .y1 = 1.0}};
  }

  // Visits every point of `node` the search may want: a leaf is scanned; an
  // inner node visits its median, then each half the search may reach, the
  // one it prefers first (a nearest search shrinks its reach as it goes).
  template <class Search>
  constexpr void descend(Node node, Search& search) const {
    if (is_leaf(node.last - node.first)) {
      for (std::size_t slot = node.first; slot < node.last; ++slot) {
        search.visit(slot);
      }
      return;
    }
    const std::size_t mid = node.first + median_offset(node.last - node.first);
    search.visit(mid);
    const double at = coordinate(points_[mid], node.axis);
    Node low{.first = node.first,
             .last = mid,
             .axis = other(node.axis),
             .bounds = node.bounds};
    Node high{.first = mid + 1,
              .last = node.last,
              .axis = other(node.axis),
              .bounds = node.bounds};
    if (node.axis == Axis::x) {
      low.bounds.x1 = at;
      high.bounds.x0 = at;
    } else {
      low.bounds.y1 = at;
      high.bounds.y0 = at;
    }
    // Nodes go by value and the order by explicit branches: MSVC 19.44's
    // constant evaluator reads a Node of the caller's frame, bound by
    // reference two calls deep, as uninitialized.
    if (search.prefers_high(node.axis, at)) {
      descend_if_reached(high, search);
      descend_if_reached(low, search);
    } else {
      descend_if_reached(low, search);
      descend_if_reached(high, search);
    }
  }

  template <class Search>
  constexpr void descend_if_reached(Node node, Search& search) const {
    if (search.may_reach(node.bounds)) {
      descend(node, search);
    }
  }

  [[nodiscard]] static constexpr double squared(MercatorDistance d) noexcept {
    return d.world_widths() * d.world_widths();
  }

  // A lower bound, the shorter way round in x, on the squared distance from
  // `p` to any point of `b`, as squared_mercator_distance computes it: never
  // above it even by an ulp, or an inclusive limit would prune a subtree
  // holding a point at exactly that limit. So dx goes through wrapped_dx,
  // as every point's distance does. For p outside [x0, x1] and a point q
  // inside, the rounded |p - q| lies between the rounded distances to the
  // edges (rounding is monotonic), and wrapped_dx is a tent in it (1 - d is
  // exact for d in [0.5, 1], Sterbenz), so its value at q is at least the
  // smaller of its values at the edges. dy, the squares and the sum keep
  // the order by monotonic rounding too.
  [[nodiscard]] static constexpr double squared_distance_to(
      MercatorPoint p, const Bounds& b) noexcept {
    const double dx = (p.x() < b.x0 or p.x() > b.x1)
                          ? std::min(detail::wrapped_dx(p.x(), b.x0),
                                     detail::wrapped_dx(p.x(), b.x1))
                          : 0.0;
    const double dy = std::max({0.0, b.y0 - p.y(), p.y() - b.y1});
    return (dx * dx) + (dy * dy);
  }

  [[nodiscard]] static constexpr bool overlaps(const MercatorBox& box,
                                               const Bounds& b) noexcept {
    if (b.y1 < box.north() or b.y0 > box.south()) {
      return false;
    }
    // The same tests as MercatorBox::contains, on the rectangle's edges: a
    // point it holds passes them only if the rectangle does.
    return box.spans_world() or (b.x1 >= box.west() and b.x0 <= box.east()) or
           b.x0 <= box.east() - 1.0;
  }

  [[nodiscard]] constexpr double squared_distance(
      MercatorPoint center, std::size_t slot) const noexcept {
    const MercatorPoint p = points_[slot];
    return detail::squared_mercator_distance(center.x(), center.y(), p.x(),
                                             p.y());
  }

  template <class F>
  struct InBox {
    const PointIndex& index;
    const MercatorBox& box;
    F& f;

    [[nodiscard]] static constexpr bool prefers_high(Axis, double) noexcept {
      return false;
    }
    [[nodiscard]] constexpr bool may_reach(const Bounds& b) const noexcept {
      return overlaps(box, b);
    }
    constexpr void visit(std::size_t slot) const {
      if (box.contains(index.points_[slot])) {
        std::invoke(f, index.ids_[slot]);
      }
    }
  };

  template <class F>
  // Not initialized here: each field is named where one is made.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
  struct Within {
    const PointIndex& index;
    MercatorPoint center;
    double limit_sq;
    F& f;

    [[nodiscard]] static constexpr bool prefers_high(Axis, double) noexcept {
      return false;
    }
    [[nodiscard]] constexpr bool may_reach(const Bounds& b) const noexcept {
      return squared_distance_to(center, b) <= limit_sq;
    }
    constexpr void visit(std::size_t slot) const {
      const double d_sq = index.squared_distance(center, slot);
      if (d_sq <= limit_sq) {
        std::invoke(f, Neighbor{.index = index.ids_[slot],
                                .distance = *MercatorDistance::in_world_widths(
                                    detail::square_root(d_sq))});
      }
    }
  };

  struct Best {
    double distance_sq;
    std::uint32_t id;
  };

  // The reach is the radius until an accepted point is found, then the best
  // distance, so far subtrees are pruned. It stays inclusive, so an equally
  // near point with a lower id is still visited and wins.
  template <class Accept>
  // Not initialized here: each field is named where one is made.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
  struct Nearest {
    const PointIndex& index;
    MercatorPoint center;
    double radius_sq;
    Accept& accept;
    std::optional<Best> best{};

    [[nodiscard]] constexpr double limit_sq() const noexcept {
      return best.transform([](const Best& b) { return b.distance_sq; })
          .value_or(radius_sq);
    }
    // The nearer half first. Which half is nearer is judged without the
    // wrap, so near x = 0 the guess can be wrong; that costs time, never a
    // result, since both halves are still tested against the reach.
    [[nodiscard]] constexpr bool prefers_high(Axis axis,
                                              double at) const noexcept {
      return coordinate(center, axis) >= at;
    }
    [[nodiscard]] constexpr bool may_reach(const Bounds& b) const noexcept {
      return squared_distance_to(center, b) <= limit_sq();
    }
    constexpr void visit(std::size_t slot) {
      const Best found{.distance_sq = index.squared_distance(center, slot),
                       .id = index.ids_[slot]};
      if (found.distance_sq > limit_sq()) {
        return;
      }
      if (best and std::pair{found.distance_sq, found.id} >
                       std::pair{best->distance_sq, best->id}) {
        return;
      }
      // Only a point that would win is asked about.
      if (std::invoke(accept, found.id)) {
        best = found;
      }
    }
  };

  // ids_[slot] is the input position of points_[slot].
  std::vector<std::uint32_t> ids_;
  std::vector<MercatorPoint> points_;
};

// Defined after the class: Clang 20 rejects, in a constant expression, an
// in-class member that calls a member template defined further down the
// class ("undefined function"); GCC accepts both.

constexpr PointIndex PointIndex::build(std::span<const MercatorPoint> points) {
  return from_entries(entries_of(points, std::identity{}));
}

template <class F>
  requires std::invocable<F&, std::uint32_t>
constexpr void PointIndex::for_each_in(const MercatorBox& box, F f) const {
  InBox<F> search{.index = *this, .box = box, .f = f};
  descend(root(), search);
}

template <class F>
  requires std::invocable<F&, Neighbor>
constexpr void PointIndex::for_each_within(MercatorPoint center,
                                           MercatorDistance radius, F f) const {
  Within<F> search{
      .index = *this, .center = center, .limit_sq = squared(radius), .f = f};
  descend(root(), search);
}

template <class Accept>
  requires std::predicate<Accept&, std::uint32_t>
constexpr std::optional<Neighbor> PointIndex::nearest_in_mercator(
    MercatorPoint center, MercatorDistance radius, Accept accept) const {
  Nearest<Accept> search{.index = *this,
                         .center = center,
                         .radius_sq = squared(radius),
                         .accept = accept};
  descend(root(), search);
  return search.best.transform([](const Best& b) {
    return Neighbor{.index = b.id,
                    .distance = *MercatorDistance::in_world_widths(
                        detail::square_root(b.distance_sq))};
  });
}

// After the template it calls: clang evaluates a constexpr call only to a
// template already defined.
constexpr std::optional<Neighbor> PointIndex::nearest_in_mercator(
    MercatorPoint center, MercatorDistance radius) const {
  return nearest_in_mercator(center, radius,
                             [](std::uint32_t) noexcept { return true; });
}

}  // namespace mov::core
