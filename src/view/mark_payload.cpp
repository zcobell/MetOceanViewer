// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/mark_payload.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/project_payload.hpp"

namespace mov::view {

namespace {

[[nodiscard]] constexpr std::size_t position(
    core::HwmCategory category) noexcept {
  return static_cast<std::size_t>(category);
}

[[nodiscard]] std::string feature_list(
    LayerId layer, std::span<const core::HighWaterMark> marks,
    std::span<const core::HwmCategory> categories) {
  // The first column is the layer's, the others the categories'.
  std::vector<io::PropertyName> names{project_property(layer)};
  std::ranges::transform(
      core::every_hwm_category, std::back_inserter(names),
      [](core::HwmCategory category) {
        return io::PropertyName::make(mark_feature::category(category)).value();
      });
  std::vector<io::PointFeature> features;
  features.reserve(marks.size());
  std::ranges::transform(
      marks | std::views::reverse, categories | std::views::reverse,
      std::back_inserter(features),
      [](const core::HighWaterMark& mark, core::HwmCategory category) {
        io::PropertyValues values{};
        values.front() = true;
        values.at(1 + position(category)) = true;
        return io::PointFeature{.location = mark.location, .values = values};
      });
  return io::format_point_feature_list(io::PropertySchema::make(names).value(),
                                       features)
      .value();  // every value is in a column that has a name
}

}  // namespace

MarkPayload::MarkPayload(LayerId layer,
                         std::span<const core::HighWaterMark> marks,
                         const core::ErrorClasses& classes)
    : layer_{layer},
      classes_{classes},
      categories_{core::to_vector(
          marks |
          std::views::transform([&classes](const core::HighWaterMark& mark) {
            return core::classify(mark, classes);
          }))},
      features_{feature_list(layer, marks, categories_)} {
  // One pass: std::ranges::count for each category would be nine.
  std::ranges::for_each(categories_, [this](core::HwmCategory category) {
    ++counts_[position(category)];
  });
}

MarkPayload hwm_payload(LayerId layer,
                        std::span<const core::HighWaterMark> marks,
                        const core::ErrorClasses& classes) {
  return MarkPayload{layer, marks, classes};
}

std::string mark_source(std::span<const MarkPayload* const> layers) {
  return io::join_feature_lists(
      core::to_vector(layers | std::views::reverse |
                      std::views::transform([](const MarkPayload* layer) {
                        return std::string_view{layer->features()};
                      })));
}

std::optional<std::uint32_t> next_mark(
    std::span<const core::HwmCategory> categories, core::HwmCategory category,
    std::optional<std::uint32_t> after) {
  const std::size_t start =
      after ? std::min(std::size_t{*after} + 1, categories.size()) : 0;
  const auto from = categories.begin() + static_cast<std::ptrdiff_t>(start);
  const auto later = std::ranges::find(from, categories.end(), category);
  const auto found =
      later != categories.end()
          ? later
          : std::ranges::find(categories.begin(), from, category);
  const bool any = later != categories.end() or found != from;
  return any ? std::optional{static_cast<std::uint32_t>(found -
                                                        categories.begin())}
             : std::nullopt;
}

}  // namespace mov::view
