// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/same_place.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

/// Whether `ndbc` is NDBC's record of the gauge `coops`.
[[nodiscard]] bool is_record_of(const PlacedStation& ndbc,
                                const PlacedStation& coops) {
  const auto* const gauge =
      std::get_if<CatalogRef<core::provider::Coops>>(&coops.ref);
  if (gauge == nullptr or
      not std::holds_alternative<CatalogRef<core::provider::Ndbc>>(ndbc.ref)) {
    return false;
  }
  const std::string_view id = gauge->id.value();
  if (not ndbc.name.starts_with(id)) {
    return false;
  }
  // The number, not the start of a longer one.
  const std::string_view rest = ndbc.name.substr(id.size());
  return rest.empty() or not(rest.front() >= '0' and rest.front() <= '9');
}

}  // namespace

bool at_one_place(const PlacedStation& a, const PlacedStation& b) {
  // The cheap test first: a selection asks it of every station there is. A
  // degree of latitude is more than 110 km.
  constexpr double farthest_latitude =
      twin_reach.as(core::LengthUnit::meter) / 110'000.0;
  if (std::abs(a.at.lat() - b.at.lat()) > farthest_latitude) {
    return false;
  }
  const core::Length apart = core::distance(a.at, b.at);
  return apart <= one_place or
         (apart <= twin_reach and (is_record_of(a, b) or is_record_of(b, a)));
}

}  // namespace mov::view
