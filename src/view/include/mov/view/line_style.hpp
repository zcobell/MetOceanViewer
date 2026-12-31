// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "mov/core/enum_table.hpp"
#include "mov/io/line_style.hpp"

/// How a line of the chart is stroked (docs/chart-design.md §5.2, decision
/// 156).
namespace mov::view {

/// The user's choice for the lines of a project layer. The short dash is not
/// among them: it says that a line is a predicted tide.
enum class LineStyle : std::uint8_t { solid, long_dashes, dotted };

/// Every style, in the order of the layer's menu.
inline constexpr std::array line_styles{
    LineStyle::solid, LineStyle::long_dashes, LineStyle::dotted};
static_assert(core::indexed_by_enumerator(line_styles));

/// The style in that row of the menu; nullopt for a row that it does not have.
[[nodiscard]] constexpr std::optional<LineStyle> line_style_at(
    std::size_t row) noexcept {
  return row < line_styles.size() ? std::optional{line_styles.at(row)}
                                  : std::nullopt;
}

/// The style of a session's file, of either version.
[[nodiscard]] constexpr LineStyle line_style_of(io::LineStyle style) noexcept {
  switch (style) {
    case io::LineStyle::long_dashes:
      return LineStyle::long_dashes;
    case io::LineStyle::dotted:
      return LineStyle::dotted;
    case io::LineStyle::solid:
      break;
  }
  return LineStyle::solid;
}

/// What a line is stroked with. Tokens.lineDashes and Tokens.swatchBars are
/// indexed by it.
enum class LinePattern : std::uint8_t {
  solid,
  short_dashes,  ///< a prediction's, and nothing else's
  long_dashes,
  dotted,
};

[[nodiscard]] constexpr LinePattern pattern_of(LineStyle style) noexcept {
  switch (style) {
    case LineStyle::long_dashes:
      return LinePattern::long_dashes;
    case LineStyle::dotted:
      return LinePattern::dotted;
    case LineStyle::solid:
      break;
  }
  return LinePattern::solid;
}

}  // namespace mov::view
