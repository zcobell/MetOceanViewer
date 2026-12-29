// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/project_payload.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

io::PropertyName project_property(LayerId layer) {
  // "layer_" and at most ten digits: a valid name, never too long.
  return io::PropertyName::make(std::format("layer_{}", layer.value())).value();
}

PositionKey position_key(core::Location at) noexcept {
  constexpr double per_degree = 1e5;
  constexpr std::uint64_t around = 36'000'000;  // of longitude
  // As floats: the two files of one place would else fall on two sides of a
  // cell's edge, a quarter of the time where they have all their digits.
  // Counted from the least latitude and longitude, so neither is negative; 180
  // degrees east is 180 west.
  const auto cells = [](double degrees, double least) {
    return static_cast<std::uint64_t>(std::llround(
        (static_cast<double>(static_cast<float>(degrees)) - least) *
        per_degree));
  };
  const std::uint64_t north = cells(at.lat(), -90.0);
  const std::uint64_t east = cells(at.lon(), -180.0) % around;
  return PositionKey{(north * around) + east};
}

namespace {

/// The features of `stations`, each marked as `layer`'s and with its ring.
[[nodiscard]] std::string feature_list(LayerId layer,
                                       std::span<const core::Location> stations,
                                       std::span<const RingPlace> rings) {
  // The columns, in the order of `names`.
  constexpr std::size_t of_layer = 0;
  constexpr std::size_t undrawn = 1;
  constexpr std::size_t second_ring = 2;
  const auto name = [](std::string_view text) {
    return io::PropertyName::make(text).value();
  };
  const std::array names{project_property(layer),
                         name(project_feature::undrawn),
                         name(project_feature::ring(RingStep::all[1])),
                         name(project_feature::ring(RingStep::all[2]))};
  static_assert(std::tuple_size_v<decltype(names)> ==
                second_ring + RingStep::count - 1);
  const auto values_of = [](RingPlace ring) {
    io::PropertyValues values{};
    values[of_layer] = true;
    if (not ring.step) {
      values[undrawn] = true;
    } else if (*ring.step != RingStep{}) {
      values[second_ring + ring.step->index() - 1] = true;
    }
    return values;
  };
  const auto features = core::to_vector(
      std::views::iota(std::uint32_t{0},
                       static_cast<std::uint32_t>(stations.size())) |
      std::views::transform([&](std::uint32_t i) {
        return io::PointFeature{.location = stations[i],
                                .values = values_of(ring_of(rings, i))};
      }));
  return io::format_point_feature_list(io::PropertySchema::make(names).value(),
                                       features)
      .value();  // every value is in a column that has a name
}

}  // namespace

ProjectPayload::ProjectPayload(LayerId layer,
                               std::span<const core::Location> stations,
                               core::PointIndex index,
                               std::vector<ProjectStationRef> refs)
    : layer_{layer},
      locations_{stations.begin(), stations.end()},
      position_keys_{
          core::to_vector(stations | std::views::transform(position_key))},
      features_{feature_list(layer, stations, {})},
      index_{std::move(index)},
      refs_{std::move(refs)} {
  assert(index_.size() == refs_.size());
}

std::string ProjectPayload::features_with(
    std::span<const RingPlace> rings) const {
  return rings.empty() ? features_ : feature_list(layer_, locations_, rings);
}

ProjectPayload build_project_payload(LayerId layer,
                                     std::span<const core::Location> stations) {
  // Built first: it throws past max_size, so every position below fits the
  // ref's 32 bits.
  core::PointIndex index = core::PointIndex::build(stations);
  return ProjectPayload{
      layer, stations, std::move(index),
      core::to_vector(
          std::views::iota(std::uint32_t{0},
                           static_cast<std::uint32_t>(stations.size())) |
          std::views::transform([layer](std::uint32_t i) {
            return ProjectStationRef{.layer = layer, .station = i};
          }))};
}

std::string project_source(std::span<const SourceLayer> layers) {
  // The nested layers' features, written anew: the lists below view them.
  const std::vector<std::string> nested = core::to_vector(
      layers | std::views::transform([](const SourceLayer& layer) {
        return layer.rings.empty() ? std::string{}
                                   : layer.payload->features_with(layer.rings);
      }));
  const auto list_of = [](const SourceLayer& layer, const std::string& anew) {
    return std::string_view{layer.rings.empty() ? layer.payload->features()
                                                : anew};
  };
  std::vector<std::string_view> lists;
  lists.reserve(layers.size());
  std::ranges::transform(layers, nested, std::back_inserter(lists), list_of);
  return io::join_feature_lists(lists);
}

}  // namespace mov::view
