// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/axis_key.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

AxisDatum axis_datum(const core::SeriesMeta& meta, const StationRef& owner) {
  if (not core::datum_applicable(meta.quantity())) {
    return NoDatum{};
  }
  const std::optional<core::VerticalDatum> datum = meta.datum();
  if (not datum) {
    return UnsetDatum{.station = owner};
  }
  if (not core::comparable_across_stations(*datum)) {
    return StationDatum{.station = owner};
  }
  return CommonDatum{.datum = *datum};
}

AxisUnit axis_unit(const core::SeriesMeta& meta, const StationRef& owner) {
  if (not meta.unit()) {
    return UnsetUnit{.station = owner};
  }
  return *meta.unit();
}

/// The stable group-by of `items` under ==, each group keyed by `key_of` its
/// first item, which stands for the group in the comparison.
template <class Item, class KeyOf>
std::vector<AxisGroup> grouped(std::span<const Item> items, KeyOf key_of) {
  std::vector<AxisGroup> groups;
  for (const std::size_t i : std::views::iota(std::size_t{0}, items.size())) {
    const auto group = std::ranges::find_if(groups, [&](const AxisGroup& g) {
      return items[g.series.front()] == items[i];
    });
    if (group != groups.end()) {
      group->series.push_back(i);
    } else {
      groups.push_back(
          AxisGroup{.key = std::invoke(key_of, items[i]), .series = {i}});
    }
  }
  return groups;
}

}  // namespace

AxisKey axis_key(const core::SeriesMeta& meta, const StationRef& owner) {
  return AxisKey{{.quantity = core::axis_quantity(meta.quantity()),
                  .unit = axis_unit(meta, owner),
                  .datum = axis_datum(meta, owner)}};
}

std::vector<AxisGroup> axis_groups(std::span<const AxisKey> keys) {
  return grouped(keys, std::identity{});
}

std::vector<AxisGroup> member_panes(std::span<const MemberSeries> series) {
  return grouped(series, &MemberSeries::key);
}

}  // namespace mov::view
