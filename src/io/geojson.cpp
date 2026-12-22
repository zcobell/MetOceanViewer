// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/geojson.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>

#include "mov/core/joined.hpp"
#include "mov/io/detail/json_write.hpp"

namespace mov::io {

namespace {

// About what one feature with two properties takes, so the string grows
// once or twice for a catalog rather than at every feature.
constexpr std::size_t bytes_per_feature = 128;

// The collection around the features.
constexpr std::string_view collection_head =
    R"({"type":"FeatureCollection","features":[)";
constexpr std::string_view collection_tail = "]}";

/// The first column at or past `columns` with a value, if any.
std::optional<std::size_t> first_outside(const PropertyValues& values,
                                         std::size_t columns) {
  const auto outside = std::span{values}.subspan(columns);
  const auto found = std::ranges::find_if(
      outside, [](const std::optional<bool>& v) { return v.has_value(); });
  if (found == outside.end()) {
    return std::nullopt;
  }
  return columns + static_cast<std::size_t>(found - outside.begin());
}

/// The coordinate with -0 as 0: GeoJSON readers take "-0" for the integer
/// 0 anyway, and the text stays one form per position.
double unsigned_zero(double v) { return v == 0.0 ? 0.0 : v; }

void append_properties(std::string& out, const PropertySchema& schema,
                       const PropertyValues& values) {
  const auto names = schema.names();
  out += R"("properties":{)";
  core::append_joined(
      out,
      std::views::iota(std::size_t{0}, names.size()) |
          std::views::filter(
              [&values](std::size_t c) { return values[c].has_value(); }),
      ",", [&](std::string& o, std::size_t c) {
        o += '"';
        o += names[c].view();  // a PropertyName needs no escaping
        o += values[c].value_or(false) ? R"(":true)" : R"(":false)";
      });
  out += '}';
}

void append_feature(std::string& out, const PropertySchema& schema,
                    const PointFeature& feature) {
  out += R"({"type":"Feature","geometry":{"type":"Point","coordinates":[)";
  detail::json_text::append_shortest(out,
                                     unsigned_zero(feature.location.lon()));
  out += ',';
  detail::json_text::append_shortest(out,
                                     unsigned_zero(feature.location.lat()));
  out += "]},";
  append_properties(out, schema, feature.values);
  out += '}';
}

}  // namespace

std::expected<std::string, ValueOutsideSchema> format_point_feature_list(
    const PropertySchema& schema, std::span<const PointFeature> features) {
  const std::size_t columns = schema.names().size();
  for (std::size_t i = 0; i < features.size(); ++i) {
    if (const auto column = first_outside(features[i].values, columns)) {
      return std::unexpected{
          ValueOutsideSchema{.feature = i, .column = *column}};
    }
  }
  std::string out;
  out.reserve(features.size() * bytes_per_feature);
  core::append_joined(out, features, ",",
                      [&schema](std::string& o, const PointFeature& f) {
                        append_feature(o, schema, f);
                      });
  return out;
}

std::string join_feature_lists(std::span<const std::string_view> lists) {
  std::size_t bytes = collection_head.size() + collection_tail.size();
  for (const std::string_view list : lists) {
    bytes += list.size() + 1;
  }
  std::string out;
  out.reserve(bytes);
  out += collection_head;
  core::append_joined(out, lists | std::views::filter([](std::string_view l) {
                             return not l.empty();
                           }),
                      ",");
  out += collection_tail;
  return out;
}

std::expected<std::string, ValueOutsideSchema> format_point_features(
    const PropertySchema& schema, std::span<const PointFeature> features) {
  return format_point_feature_list(schema, features)
      .transform([](const std::string& list) {
        return join_feature_lists(std::array<std::string_view, 1>{list});
      });
}

}  // namespace mov::io
