// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/point_index.hpp"

#include <span>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"

namespace mov::core {

PointIndex PointIndex::build(std::span<const Location> points) {
  return from_entries(entries_of(points, to_mercator));
}

}  // namespace mov::core
