// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/command.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <optional>
#include <utility>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"

namespace mov::cli {

std::optional<TextFormat> text_format(OutputFormat format) {
  switch (format) {
    case OutputFormat::netcdf:
      return std::nullopt;
    case OutputFormat::imeds:
      return TextFormat::imeds;
    case OutputFormat::csv:
      return TextFormat::csv;
    case OutputFormat::json:
      return TextFormat::json;
  }
  std::unreachable();  // the switch is total
}

std::optional<StationIndices> StationIndices::make(
    std::vector<std::size_t> indices) {
  std::vector<std::size_t> sorted = indices;
  std::ranges::sort(sorted);
  if (std::ranges::adjacent_find(sorted) != sorted.end()) {
    return std::nullopt;
  }
  return StationIndices{std::move(indices)};
}

std::expected<ClassBreaks, core::ClassBreaksError> ClassBreaks::make(
    const Values& values, core::LengthUnit unit) {
  core::ErrorClasses::Breaks lengths{};
  std::ranges::transform(values, lengths.begin(), [unit](double v) {
    return core::Length::in(v, unit);
  });
  return core::ErrorClasses::make(lengths).transform(
      [&](const core::ErrorClasses& classes) {
        return ClassBreaks{values, classes};
      });
}

ClassBreaks ClassBreaks::default_for(core::LengthUnit unit) {
  if (unit == core::LengthUnit::foot) {
    return ClassBreaks{Values{-5.0, -3.5, -1.5, 0.0, 1.5, 3.5, 5.0},
                       core::ErrorClasses::feet_default()};
  }
  return ClassBreaks{Values{-1.5, -1.0, -0.5, 0.0, 0.5, 1.0, 1.5},
                     core::ErrorClasses::meters_default()};
}

}  // namespace mov::cli
