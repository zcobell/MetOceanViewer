// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/command.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/coops.hpp"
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

std::string network_choices() {
  // All but the last with a comma: "coops, usgs or ndbc".
  return std::format(
      "{} or {}",
      core::joined(network_words | std::views::take(network_words.size() - 1),
                   ", "),
      network_words.back());
}

std::optional<CoopsChoice> CoopsChoice::of(core::coops::Product product) {
  const auto* met = std::get_if<core::coops::Meteorological>(&product);
  if (met != nullptr and met->product == core::coops::Met::wind) {
    return std::nullopt;
  }
  return CoopsChoice{product, std::nullopt};
}

CoopsChoice CoopsChoice::wind(core::coops::MetInterval interval,
                              WindComponent component) {
  return CoopsChoice{
      core::coops::Meteorological{.product = core::coops::Met::wind,
                                  .interval = interval},
      component};
}

std::optional<BoundingBox> BoundingBox::make(double west, double south,
                                             double east,
                                             double north) noexcept {
  const bool valid = west >= -180.0 and east <= 180.0 and west < east and
                     south >= -90.0 and north <= 90.0 and south < north;
  if (not valid) {  // NaN fails every comparison above
    return std::nullopt;
  }
  return BoundingBox{west, south, east, north};
}

bool BoundingBox::contains(const core::Location& p) const noexcept {
  return p.lon() >= west_ and p.lon() <= east_ and p.lat() >= south_ and
         p.lat() <= north_;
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
