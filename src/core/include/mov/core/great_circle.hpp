// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/units.hpp"

// Great-circle geometry on a sphere of the WGS 84 mean radius (decision 71):
// the distance that pairing and the CLI's --near use, and the initial
// bearing. Errors against the ellipsoid are up to about 0.5 %, far below
// what a tolerance of metres to kilometres notices.

namespace mov::core {

/// The WGS 84 mean radius R1 = (2a + b) / 3, rounded to 0.1 m.
inline constexpr Length earth_mean_radius =
    Length::in(6'371'008.8, LengthUnit::meter);

/// The great-circle distance between `a` and `b` on a sphere of
/// earth_mean_radius, by the haversine formula, which keeps its precision at
/// the short range pairing works at.
[[nodiscard]] Length distance(Location a, Location b) noexcept;

/// A direction in degrees clockwise from true north, in [0, 360).
class Bearing {
 public:
  [[nodiscard]] constexpr double degrees() const noexcept { return degrees_; }

  friend constexpr bool operator==(Bearing, Bearing) = default;

 private:
  friend std::optional<Bearing> initial_bearing(Location from,
                                                Location to) noexcept;
  explicit constexpr Bearing(double degrees) noexcept : degrees_{degrees} {}

  double degrees_;
};

/// The direction in which the great circle from `from` to `to` leaves
/// `from`. nullopt where no direction is defined: when `to` is `from` (the
/// same pole at any two longitudes included) or its antipode. From a
/// pole, the bearing is taken against the pole's own longitude as its
/// meridian (from the north pole every way is south: 180 minus the
/// longitude difference).
[[nodiscard]] std::optional<Bearing> initial_bearing(Location from,
                                                     Location to) noexcept;

}  // namespace mov::core
