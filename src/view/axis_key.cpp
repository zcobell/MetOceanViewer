// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/axis_key.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/to_vector.hpp"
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

using Indices = std::vector<std::size_t>;

/// 0, 1, ... n - 1.
Indices every_index(std::size_t n) {
  return core::to_vector(std::views::iota(std::size_t{0}, n));
}

/// The stable group-by: the indices `of` in classes of equal key_of(i), the
/// classes in the order their keys first appear, each in the order of `of`.
/// key_of returns a reference.
template <class KeyOf>
std::vector<Indices> classes(std::span<const std::size_t> of, KeyOf key_of) {
  std::vector<Indices> out;
  for (const std::size_t i : of) {
    const auto found = std::ranges::find(
        out, key_of(i),
        [&](const Indices& c) -> decltype(auto) { return key_of(c.front()); });
    if (found != out.end()) {
      found->push_back(i);
    } else {
      out.push_back(Indices{i});
    }
  }
  return out;
}

/// The indices `of` grouped by their axis keys.
template <class KeyOf>
std::vector<AxisGroup> groups_of(std::span<const std::size_t> of,
                                 KeyOf key_of) {
  std::vector<Indices> members = classes(of, key_of);
  return core::to_vector(members | std::views::transform([&key_of](Indices& c) {
                           const std::size_t first = c.front();
                           return AxisGroup{.key = key_of(first),
                                            .series = std::move(c)};
                         }));
}

}  // namespace

AxisKey::AxisKey(const AxisKey& other) = default;
AxisKey& AxisKey::operator=(const AxisKey& other) = default;

AxisKey axis_key(const core::SeriesMeta& meta, const StationRef& owner) {
  return AxisKey{{.quantity = core::axis_quantity(meta.quantity()),
                  .unit = axis_unit(meta, owner),
                  .datum = axis_datum(meta, owner)}};
}

std::vector<AxisGroup> axis_groups(std::span<const AxisKey> keys) {
  return groups_of(every_index(keys.size()),
                   [&](std::size_t i) -> const AxisKey& { return keys[i]; });
}

std::vector<AxisGroup> member_panes(std::span<const MemberAxis> series) {
  const auto member_of = [&](std::size_t i) -> const StationRef& {
    return series[i].member();
  };
  const auto key_of = [&](std::size_t i) -> const AxisKey& {
    return series[i].key();
  };
  std::vector<AxisGroup> panes;
  for (const Indices& member : classes(every_index(series.size()), member_of)) {
    std::ranges::move(groups_of(member, key_of), std::back_inserter(panes));
  }
  return panes;
}

std::vector<AxisGroup> shown_groups(std::vector<AxisGroup> groups,
                                    const std::vector<bool>& visible) {
  std::erase_if(groups, [&](const AxisGroup& g) {
    return std::ranges::none_of(
        g.series, [&](std::size_t i) { return bool{visible[i]}; });
  });
  return groups;
}

}  // namespace mov::view
