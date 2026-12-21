// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_payload.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/geo.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

// io::format_point_features' frame around the features.
constexpr std::string_view collection_head =
    R"({"type":"FeatureCollection","features":[)";
constexpr std::string_view collection_tail = "]}";

/// The features of a collection format_point_features wrote, without its
/// frame: empty for none.
[[nodiscard]] std::string_view features_of(const std::string& collection) {
  assert(collection.starts_with(collection_head) and
         collection.ends_with(collection_tail));
  return std::string_view{collection}.substr(
      collection_head.size(),
      collection.size() - collection_head.size() - collection_tail.size());
}

}  // namespace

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
      io::format_point_features(io::PropertySchema::make(names).value(),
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
  std::size_t bytes = collection_head.size() + collection_tail.size();
  for (const ProjectPayload* layer : layers) {
    bytes += layer->geojson().size() + 1;
  }
  std::string out;
  out.reserve(bytes);
  out += collection_head;
  core::append_joined(
      out, layers | std::views::transform([](const ProjectPayload* layer) {
             return features_of(layer->geojson());
           }) | std::views::filter([](std::string_view features) {
             return not features.empty();
           }),
      ",", [](std::string& o, std::string_view features) { o += features; });
  out += collection_tail;
  return out;
}

}  // namespace mov::view
