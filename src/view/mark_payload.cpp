// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/mark_payload.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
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
      marks, categories, std::back_inserter(features),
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
      counts_{},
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
  return io::join_feature_lists(core::to_vector(
      layers | std::views::transform([](const MarkPayload* layer) {
        return std::string_view{layer->features()};
      })));
}

int break_decimals(const core::ErrorClasses& classes, core::LengthUnit unit) {
  constexpr int most = 9;
  const auto is_enough = [&](int decimals) {
    const double steps = std::pow(10.0, decimals);
    std::array<double, std::tuple_size_v<core::ErrorClasses::Breaks>> rounded{};
    std::ranges::transform(
        classes.breaks(), rounded.begin(),
        [&](core::Length b) { return std::round(b.as(unit) * steps) / steps; });
    return std::ranges::adjacent_find(rounded, std::ranges::greater_equal{}) ==
               rounded.end() and
           std::ranges::equal(classes.breaks(), rounded,
                              [unit](core::Length b, double shown) {
                                return std::abs(b.as(unit) - shown) < 0.005;
                              });
  };
  const auto decimals = std::views::iota(1, most);
  const auto enough = std::ranges::find_if(decimals, is_enough);
  return enough != decimals.end() ? *enough : most;
}

}  // namespace mov::view
