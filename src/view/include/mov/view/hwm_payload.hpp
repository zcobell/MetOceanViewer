// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/view/layer_id.hpp"

/// What the map, the legend and the card take from a layer of high-water
/// marks once its classes are known.
namespace mov::view {

namespace hwm_feature {
/// The property a mark's feature has for its category, true: `hwm_dry`, or
/// `hwm_0` for the lowest class to `hwm_7`. The map colors and sizes by it, and
/// a ring about a mark (the app's MapMarks) has it for the disc's size.
[[nodiscard]] constexpr std::string_view category(
    core::HwmCategory category) noexcept {
  constexpr std::array<std::string_view, core::every_hwm_category.size()> names{
      "hwm_dry", "hwm_0", "hwm_1", "hwm_2", "hwm_3",
      "hwm_4",   "hwm_5", "hwm_6", "hwm_7"};
  return names[static_cast<std::size_t>(category)];
}
}  // namespace hwm_feature

/// The marks of a layer in one set of classes. core::classify says which class
/// each has, once, here: nothing else compares an error with a break. Other
/// classes are another payload; the marks and their index stay.
///
/// Invariant: categories()[i] is mark i of the content; features() has a
/// feature for each, the last mark's first; count() counts categories(). Only
/// hwm_payload makes one.
class HwmPayload {
 public:
  [[nodiscard]] LayerId layer() const noexcept { return layer_; }
  [[nodiscard]] const core::ErrorClasses& classes() const& noexcept {
    return classes_;
  }
  [[nodiscard]] const core::ErrorClasses& classes() const&& = delete;
  [[nodiscard]] std::span<const core::HwmCategory> categories()
      const& noexcept {
    return categories_;
  }
  [[nodiscard]] std::span<const core::HwmCategory> categories() const&& =
      delete;
  /// How many marks `category` has.
  [[nodiscard]] std::size_t count(core::HwmCategory category) const noexcept {
    return counts_[static_cast<std::size_t>(category)];
  }
  /// The marks as a GeoJSON feature list, each with its layer's
  /// project_property and its hwm_feature::category. The last mark comes
  /// first: the map draws a later feature over an earlier one, so of marks at
  /// one place the first is on top, which is the one pick finds.
  [[nodiscard]] const std::string& features() const& noexcept {
    return features_;
  }
  [[nodiscard]] const std::string& features() const&& = delete;

  friend bool operator==(const HwmPayload&, const HwmPayload&) = default;

 private:
  friend HwmPayload hwm_payload(LayerId layer,
                                std::span<const core::HighWaterMark> marks,
                                const core::ErrorClasses& classes);
  HwmPayload(LayerId layer, std::span<const core::HighWaterMark> marks,
             const core::ErrorClasses& classes);

  LayerId layer_;
  core::ErrorClasses classes_;
  std::vector<core::HwmCategory> categories_;
  std::array<std::size_t, core::every_hwm_category.size()> counts_{};
  std::string features_;
};

/// Linear in the marks; some 10 ms for 20,000, so for the pool.
[[nodiscard]] HwmPayload hwm_payload(LayerId layer,
                                     std::span<const core::HighWaterMark> marks,
                                     const core::ErrorClasses& classes);

/// The map's one source of marks: every feature of `layers` as one
/// FeatureCollection, the last layer's first, so that the first layer is drawn
/// on top, as pick has it. None may be null.
[[nodiscard]] std::string hwm_source(std::span<const HwmPayload* const> layers);

/// The first mark of `category` that comes after mark `after`, and past the
/// last mark from the first again, so `after` itself where it is the only one;
/// without `after` the first of them. nullopt where no mark has the category.
[[nodiscard]] std::optional<std::uint32_t> next_mark(
    std::span<const core::HwmCategory> categories, core::HwmCategory category,
    std::optional<std::uint32_t> after);

}  // namespace mov::view
