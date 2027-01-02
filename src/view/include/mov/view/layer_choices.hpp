// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/units.hpp"

/// What the user can choose from when a file does not say what its series are
/// (docs/phase6-design.md section 2.1).
namespace mov::view {

/// The datums that can be stated, or that heights can be put on: those that
/// mean the same at every station. First the geodetic ones of the United
/// States, then the tidal ones, mean sea level before the others from the
/// lowest up, then the national ones of other countries.
inline constexpr std::array datum_choices{
    core::VerticalDatum::navd88, core::VerticalDatum::ngvd29,
    core::VerticalDatum::igld85, core::VerticalDatum::msl,
    core::VerticalDatum::lat,    core::VerticalDatum::mllw,
    core::VerticalDatum::mlw,    core::VerticalDatum::mtl,
    core::VerticalDatum::dtl,    core::VerticalDatum::mhw,
    core::VerticalDatum::mhhw,   core::VerticalDatum::hat,
    core::VerticalDatum::odn,    core::VerticalDatum::nhn,
    core::VerticalDatum::nn,     core::VerticalDatum::nn2000,
    core::VerticalDatum::ahd,    core::VerticalDatum::tp,
    core::VerticalDatum::cgvd28, core::VerticalDatum::cgvd2013};
// A session or a file can name any of them, and then the menu must show it.
static_assert(std::ranges::all_of(
    core::Enumerators<core::VerticalDatum>::values,
    [](core::VerticalDatum datum) {
      return std::ranges::count(datum_choices, datum) ==
             (core::comparable_across_stations(datum) ? 1 : 0);
    }));

/// The quantities that can be stated: the registry's, but for a difference,
/// which no file has.
[[nodiscard]] std::span<const core::Quantity> quantity_choices();

/// The units a series of `quantity` can be stated to be in (unit_fits); of a
/// generic quantity, every unit on the list. No height is offered miles.
[[nodiscard]] std::vector<core::Unit> unit_choices(
    const core::QuantityId& quantity);

}  // namespace mov::view
