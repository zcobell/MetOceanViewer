// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"

/// GeoJSON (RFC 7946) for the map's station sources (docs/gui-design.md
/// section 5.2): points with boolean properties, written with std::format.
/// Each collection names its properties once (PropertySchema); a feature
/// holds a value per name.
namespace mov::io {

enum class PropertyNameError : std::uint8_t {
  empty,
  too_long,           // more than PropertyName::max_length characters
  invalid_character,  // not a-z first, then a-z, 0-9, '_' or '.'
};

/// The name of a feature property: a lower-case ASCII letter, then
/// lower-case letters, digits, '_' and '.', at most max_length characters (a
/// station-type token such as "noaa_coops.water_level", "active"). Such a
/// name needs no escaping in JSON and reads the same in a MapLibre
/// ["get", name] expression, which takes the name whole (a '.' is not a
/// path). Holds its own characters; built only by make.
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
          return lower(c) or digit(c) or c == '_' or c == '.';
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
  [[nodiscard]] std::string_view view() const&& = delete;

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

enum class PropertySchemaError : std::uint8_t {
  too_many,   // more than PropertySchema::max_properties names
  duplicate,  // a name twice
};

/// The properties of every feature of a collection, by name and in order:
/// column c of a feature's values is the property names()[c]. At most
/// max_properties names, each once. Built only by make.
class PropertySchema {
 public:
  /// Seven station types and `active` fit with room to spare.
  static constexpr std::size_t max_properties = 16;

  [[nodiscard]] static constexpr std::expected<PropertySchema,
                                               PropertySchemaError>
  make(std::span<const PropertyName> names) {
    if (names.size() > max_properties) {
      return std::unexpected{PropertySchemaError::too_many};
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (std::ranges::contains(names.first(i), names[i])) {
        return std::unexpected{PropertySchemaError::duplicate};
      }
    }
    return PropertySchema{std::vector(names.begin(), names.end())};
  }

  [[nodiscard]] constexpr std::span<const PropertyName> names()
      const& noexcept {
    return names_;
  }
  [[nodiscard]] std::span<const PropertyName> names() const&& = delete;

  /// The column of a name; nullopt when the schema does not have it.
  [[nodiscard]] constexpr std::optional<std::size_t> column(
      const PropertyName& name) const noexcept {
    const auto found = std::ranges::find(names_, name);
    if (found == names_.end()) {
      return std::nullopt;
    }
    return static_cast<std::size_t>(found - names_.begin());
  }

  friend constexpr bool operator==(const PropertySchema&,
                                   const PropertySchema&) = default;

 private:
  explicit constexpr PropertySchema(std::vector<PropertyName> names)
      : names_{std::move(names)} {}

  std::vector<PropertyName> names_;
};

/// A feature's property values by schema column: true, false, or absent
/// (nullopt: the feature has no such property, and it is not written).
using PropertyValues =
    std::array<std::optional<bool>, PropertySchema::max_properties>;

/// A point and its property values, columns of the collection's schema.
// Not initialized here: each field is named where one is made.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct PointFeature {
  core::Location location;
  PropertyValues values;
  friend constexpr bool operator==(const PointFeature&,
                                   const PointFeature&) = default;
};

/// A feature with a value in a column past its schema's names.
struct ValueOutsideSchema {
  std::size_t feature;
  std::size_t column;
  friend constexpr bool operator==(const ValueOutsideSchema&,
                                   const ValueOutsideSchema&) = default;
};

/// A FeatureCollection of the points, on one line and without white space:
///
///   {"type":"FeatureCollection","features":[{"type":"Feature",
///    "geometry":{"type":"Point","coordinates":[-87.2112,30.4044]},
///    "properties":{"noaa_coops.water_level":true,"noaa_coops.met":true}},...]}
///
/// Feature i is features[i]. Coordinates are longitude then latitude, each
/// in the shortest text that reads back as the same double (-0 is written
/// as 0). A feature's properties are its present values, in schema order;
/// one without any has "properties":{}. ValueOutsideSchema, for the first
/// feature with one, when a value is present in a column the schema has no
/// name for.
[[nodiscard]] std::expected<std::string, ValueOutsideSchema>
format_point_features(const PropertySchema& schema,
                      std::span<const PointFeature> features);

/// The features format_point_features writes, without the collection
/// around them: the Feature objects joined by commas, empty for none. A
/// source of many parts (the project layers, one list each) writes each
/// part once and joins them with join_feature_lists.
[[nodiscard]] std::expected<std::string, ValueOutsideSchema>
format_point_feature_list(const PropertySchema& schema,
                          std::span<const PointFeature> features);

/// One FeatureCollection of the feature lists, in order: lists from
/// format_point_feature_list, the empty ones skipped. One list gives
/// what format_point_features gives for its features.
[[nodiscard]] std::string join_feature_lists(
    std::span<const std::string_view> lists);

}  // namespace mov::io
