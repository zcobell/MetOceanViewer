// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_payload.hpp"

#include <cstdint>
#include <ranges>
#include <span>
#include <utility>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

ProjectPayload build_project_payload(LayerId layer,
                                     std::span<const core::Location> stations) {
  // Built first: it throws past max_size, so every position below fits the
  // ref's 32 bits.
  core::PointIndex index = core::PointIndex::build(stations);
  const auto features = core::to_vector(
      stations | std::views::transform([](const core::Location& at) {
        return io::PointFeature{.location = at, .values = {}};
      }));
  return ProjectPayload{
      io::format_point_features(io::PropertySchema::make({}).value(), features)
          .value(),  // no columns, so no value outside them
      std::move(index),
      core::to_vector(
          std::views::iota(std::uint32_t{0},
                           static_cast<std::uint32_t>(stations.size())) |
          std::views::transform([layer](std::uint32_t i) {
            return ProjectStationRef{.layer = layer, .station = i};
          }))};
}

}  // namespace mov::view
