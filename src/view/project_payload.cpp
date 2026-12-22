// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_payload.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

io::PropertyName project_property(LayerId layer) {
  // "layer_" and at most ten digits: a valid name, never too long.
  return io::PropertyName::make(std::format("layer_{}", layer.value())).value();
}

ProjectPayload build_project_payload(LayerId layer,
                                     std::span<const core::Location> stations) {
  // Built first: it throws past max_size, so every position below fits the
  // ref's 32 bits.
  core::PointIndex index = core::PointIndex::build(stations);
  const std::array names{project_property(layer)};
  io::PropertyValues marked{};
  marked[0] = true;
  const auto features = core::to_vector(
      stations | std::views::transform([&marked](const core::Location& at) {
        return io::PointFeature{.location = at, .values = marked};
      }));
  return ProjectPayload{
      io::format_point_feature_list(io::PropertySchema::make(names).value(),
                                    features)
          .value(),  // one column, and every value in it
      std::move(index),
      core::to_vector(
          std::views::iota(std::uint32_t{0},
                           static_cast<std::uint32_t>(stations.size())) |
          std::views::transform([layer](std::uint32_t i) {
            return ProjectStationRef{.layer = layer, .station = i};
          }))};
}

std::string project_source(std::span<const ProjectPayload* const> layers) {
  const std::vector<std::string_view> lists = core::to_vector(
      layers | std::views::transform([](const ProjectPayload* layer) {
        return std::string_view{layer->features()};
      }));
  return io::join_feature_lists(lists);
}

}  // namespace mov::view
