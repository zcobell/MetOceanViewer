// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/geojson.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

#include "mov/io/detail/json_write.hpp"

namespace mov::io {

namespace {

// About what one feature with two properties takes, so the string grows
// once or twice for a catalog rather than at every feature.
constexpr std::size_t bytes_per_feature = 128;

void append_properties(std::string& out,
                       std::span<const BoolProperty> properties) {
  out += R"("properties":{)";
  bool first = true;
  for (std::size_t i = 0; i < properties.size(); ++i) {
    const BoolProperty& p = properties[i];
    const auto earlier = properties.first(i);
    if (std::ranges::contains(earlier, p.name, &BoolProperty::name)) {
      continue;  // the first of a name wins
    }
    if (not first) {
      out += ',';
    }
    first = false;
    out += '"';
    out += p.name.view();  // a PropertyName needs no escaping
    out += p.value ? R"(":true)" : R"(":false)";
  }
  out += '}';
}

void append_feature(std::string& out, const PointFeature& feature) {
  out += R"({"type":"Feature","geometry":{"type":"Point","coordinates":[)";
  detail::json_text::append_shortest(out, feature.location.lon());
  out += ',';
  detail::json_text::append_shortest(out, feature.location.lat());
  out += "]},";
  append_properties(out, feature.properties);
  out += '}';
}

}  // namespace

std::string format_point_features(std::span<const PointFeature> features) {
  std::string out;
  out.reserve((features.size() * bytes_per_feature) + 64);
  out += R"({"type":"FeatureCollection","features":[)";
  for (std::size_t i = 0; i < features.size(); ++i) {
    if (i != 0) {
      out += ',';
    }
    append_feature(out, features[i]);
  }
  out += "]}";
  return out;
}

}  // namespace mov::io
