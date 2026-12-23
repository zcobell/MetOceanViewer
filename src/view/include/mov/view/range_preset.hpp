// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/enum_table.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/windows.hpp"

namespace mov::view {

/// The Range field's presets (docs/gui-design.md section 4.7): the latest
/// 24 hours, 3, 5 or 30 days, each ending now floored to the minute
/// (core::range_at). Custom is not a preset: it is a core::Between range.
/// 30 days because several candidate networks keep about a month of
/// real-time data (decision 119).
enum class RangePreset : std::uint8_t {
  last_24_hours,
  last_3_days,
  last_5_days,
  last_30_days,
};
inline constexpr std::array every_range_preset{
    RangePreset::last_24_hours, RangePreset::last_3_days,
    RangePreset::last_5_days, RangePreset::last_30_days};

/// One preset's row: its label in the Range field and its menu, and its
/// span.
struct RangePresetInfo {
  RangePreset preset;
  std::string_view label;
  core::WindowSpan span;
};

/// One row per preset, in enumerator order, which is the order the Range
/// field shows them in. Spans strictly increase, so no two presets make one
/// range.
inline constexpr std::array range_preset_table{
    RangePresetInfo{.preset = RangePreset::last_24_hours,
                    .label = "Last 24 hours",
                    .span = core::WindowSpan::of<24, std::chrono::hours>()},
    RangePresetInfo{.preset = RangePreset::last_3_days,
                    .label = "Last 3 days",
                    .span = core::WindowSpan::of<3, std::chrono::days>()},
    RangePresetInfo{.preset = RangePreset::last_5_days,
                    .label = "Last 5 days",
                    .span = core::WindowSpan::of<5, std::chrono::days>()},
    RangePresetInfo{.preset = RangePreset::last_30_days,
                    .label = "Last 30 days",
                    .span = core::WindowSpan::of<30, std::chrono::days>()},
};
static_assert(range_preset_table.size() == every_range_preset.size() and
              core::indexed_by_enumerator(range_preset_table,
                                          &RangePresetInfo::preset) and
              std::ranges::is_sorted(range_preset_table, std::ranges::less{},
                                     &RangePresetInfo::span) and
              std::ranges::adjacent_find(range_preset_table, {},
                                         &RangePresetInfo::span) ==
                  range_preset_table.end());

[[nodiscard]] constexpr const RangePresetInfo& info(RangePreset p) noexcept {
  return range_preset_table[static_cast<std::size_t>(p)];
}

/// The query range a preset sets.
[[nodiscard]] constexpr core::QueryRange range_of(RangePreset p) noexcept {
  return core::Latest{.span = info(p).span};
}

/// The preset a query range is, which the Range field shows as chosen;
/// nullopt for a Custom (Between) range or a Latest of another span.
[[nodiscard]] constexpr std::optional<RangePreset> preset_of(
    const core::QueryRange& range) noexcept {
  // holds_alternative and get, not get_if: GCC 14 with ASan cannot compare
  // the address of a static object with null in a constant expression.
  if (not std::holds_alternative<core::Latest>(range)) {
    return std::nullopt;
  }
  const auto row =
      std::ranges::find(range_preset_table, std::get<core::Latest>(range).span,
                        &RangePresetInfo::span);
  if (row == range_preset_table.end()) {
    return std::nullopt;
  }
  return row->preset;
}

/// The range menu's last row, after the presets: a fixed range
/// (core::Between) the user sets with a start and an end.
inline constexpr std::string_view custom_range_label = "Custom range";
inline constexpr std::size_t custom_range_row = range_preset_table.size();

/// The range menu's labels: the presets', then Custom.
inline constexpr auto range_menu_labels = [] {
  std::array<std::string_view, range_preset_table.size() + 1> labels{};
  std::ranges::copy(
      range_preset_table | std::views::transform(&RangePresetInfo::label),
      labels.begin());
  labels[custom_range_row] = custom_range_label;
  return labels;
}();

/// The range menu's row of a query range: its preset's row (the preset's
/// enumerator), else the Custom row (a Between, or a Latest of a span no
/// preset has).
[[nodiscard]] constexpr std::size_t range_row(
    const core::QueryRange& range) noexcept {
  return preset_of(range)
      .transform([](RangePreset p) {
        return static_cast<std::size_t>(std::to_underlying(p));
      })
      .value_or(custom_range_row);
}

}  // namespace mov::view
