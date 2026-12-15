// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "mov/core/geo.hpp"

/// GeoJSON (RFC 7946) for the map's station sources (docs/gui-design.md
/// section 5.2): points with boolean properties, written with std::format.
namespace mov::io {

enum class PropertyNameError : std::uint8_t {
  empty,
  too_long,           // more than PropertyName::max_length characters
  invalid_character,  // not a-z first, then a-z, 0-9 or '_'
};

/// The name of a feature property: a lower-case ASCII letter, then
/// lower-case letters, digits and '_', at most max_length characters (a
/// station-type token, "active"). Such a name needs no escaping in JSON and
/// reads the same in a MapLibre ["get", name] expression. Holds its own
/// characters; built only by make.
class PropertyName {
 public:
  static constexpr std::size_t max_length = 32;

  [[nodiscard]] static constexpr std::expected<PropertyName, PropertyNameError>
  make(std::string_view text) noexcept {
    const auto lower = [](char c) { return c >= 'a' and c <= 'z'; };
    const auto digit = [](char c) { return c >= '0' and c <= '9'; };
    if (text.empty()) {
      return std::unexpected{PropertyNameError::empty};
    }
    if (text.size() > max_length) {
      return std::unexpected{PropertyNameError::too_long};
    }
    if (not lower(text.front()) or not std::ranges::all_of(text, [&](char c) {
          return lower(c) or digit(c) or c == '_';
        })) {
      return std::unexpected{PropertyNameError::invalid_character};
    }
    std::array<char, max_length> chars{};
    std::ranges::copy(text, chars.begin());
    return PropertyName{chars, static_cast<std::uint8_t>(text.size())};
  }

  [[nodiscard]] constexpr std::string_view view() const& noexcept {
    return {chars_.data(), size_};
  }
  std::string_view view() const&& = delete;

  friend constexpr bool operator==(const PropertyName& a,
                                   const PropertyName& b) noexcept {
    return a.view() == b.view();
  }

 private:
  constexpr PropertyName(std::array<char, max_length> chars,
                         std::uint8_t size) noexcept
      : chars_{chars}, size_{size} {}

  std::array<char, max_length> chars_;
  std::uint8_t size_;
};

/// A boolean property of a feature.
struct BoolProperty {
  PropertyName name;
  bool value;
  friend constexpr bool operator==(const BoolProperty&,
                                   const BoolProperty&) = default;
};

/// A point and its properties, as format_point_features takes them. The
/// span must outlive the call.
struct PointFeature {
  core::Location location;
  std::span<const BoolProperty> properties;
};

/// A FeatureCollection of the points, on one line and without white space:
///
///   {"type":"FeatureCollection","features":[{"type":"Feature",
///    "geometry":{"type":"Point","coordinates":[-87.2112,30.4044]},
///    "properties":{"water_level":true,"met":true}},...]}
///
/// Feature i is features[i]. Coordinates are longitude then latitude, each
/// in the shortest text that reads back as the same double. Properties are
/// written in the given order; of two with one name the first is written
/// and the second skipped, so a name appears once per feature. A feature
/// without properties has "properties":{}.
[[nodiscard]] std::string format_point_features(
    std::span<const PointFeature> features);

}  // namespace mov::io
