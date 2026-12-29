// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_id.hpp"

/// What the map, the legend and the card take from a layer of high-water
/// marks once its classes are known (docs/phase6-design.md section 4.2).
namespace mov::view {

namespace mark_feature {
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
}  // namespace mark_feature

/// The marks of a layer in one set of classes. core::classify says which class
/// each has, once, here: nothing else compares an error with a break. Other
/// classes are another payload; the marks and their index stay.
///
/// Invariant: feature i of features(), categories()[i] and mark i of the
/// content are the same mark, and counts() are those of categories(). Only
/// hwm_payload makes one.
class MarkPayload {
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
  /// project_property and its mark_feature::category.
  [[nodiscard]] const std::string& features() const& noexcept {
    return features_;
  }
  [[nodiscard]] const std::string& features() const&& = delete;

  friend bool operator==(const MarkPayload&, const MarkPayload&) = default;

 private:
  friend MarkPayload hwm_payload(LayerId layer,
                                 std::span<const core::HighWaterMark> marks,
                                 const core::ErrorClasses& classes);
  MarkPayload(LayerId layer, std::span<const core::HighWaterMark> marks,
              const core::ErrorClasses& classes);

  LayerId layer_;
  core::ErrorClasses classes_;
  std::vector<core::HwmCategory> categories_;
  std::array<std::size_t, core::every_hwm_category.size()> counts_;
  std::string features_;
};

/// Linear in the marks; tens of milliseconds for 20,000, so for the pool.
[[nodiscard]] MarkPayload hwm_payload(
    LayerId layer, std::span<const core::HighWaterMark> marks,
    const core::ErrorClasses& classes);

/// The map's one source of marks: every feature of `layers`, in their order,
/// as one FeatureCollection. None may be null.
[[nodiscard]] std::string mark_source(
    std::span<const MarkPayload* const> layers);

/// The fewest decimals, at least one, with which every break written in `unit`
/// is right to half a hundredth and no two read the same: 1 for the half
/// metres, 2 for the same in feet (-4.92, -3.28, ...). Never more than nine,
/// which keep apart what ErrorClasses does in metres.
[[nodiscard]] int break_decimals(const core::ErrorClasses& classes,
                                 core::LengthUnit unit);

}  // namespace mov::view
