// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/station_payload.hpp"

#include <algorithm>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::view {

namespace {

/// The property a USGS site that is not current carries, as `false`.
constexpr std::string_view active_property = "active";

/// Whether P's features carry the `active` property (decision 92's
/// current sites are USGS's).
template <io::CatalogProvider P>
constexpr bool has_active_property = std::same_as<P, core::provider::Usgs>;

/// The columns of P's schema: its types, plus `active` where P has it.
template <io::CatalogProvider P>
constexpr std::size_t column_count =
    core::station_types_of<P>().size() + (has_active_property<P> ? 1U : 0U);

// The schema below always builds: every type token is a property name and
// none is `active`, so the names are unique (core's tokens are), and each
// provider's columns fit.
static_assert(std::ranges::all_of(
    core::station_type_table, [](const core::StationTypeInfo& row) {
      return io::PropertyName::make(row.token).has_value() and
             row.token != active_property;
    }));
static_assert(io::PropertyName::make(active_property).has_value());
static_assert(column_count<core::provider::Coops> <=
                  io::PropertySchema::max_properties and
              column_count<core::provider::Usgs> <=
                  io::PropertySchema::max_properties and
              column_count<core::provider::Ndbc> <=
                  io::PropertySchema::max_properties);

[[nodiscard]] io::PropertyName property_name(std::string_view text) {
  return io::PropertyName::make(text).value();  // checked above
}

/// P's type tokens in table order, then `active` where P has it: column c
/// of a feature is type c of station_types_of<P>().
template <io::CatalogProvider P>
[[nodiscard]] io::PropertySchema schema_of() {
  std::vector<io::PropertyName> names =
      core::to_vector(core::station_types_of<P>() |
                      std::views::transform([](core::StationType t) {
                        return property_name(core::to_token(t));
                      }));
  if constexpr (has_active_property<P>) {
    names.push_back(property_name(active_property));
  }
  return io::PropertySchema::make(names).value();  // asserted above
}

/// A catalog entry the map draws, with its types, derived once.
template <io::CatalogProvider P>
struct Drawn {
  std::reference_wrapper<const io::CatalogEntry<P>> entry;
  core::TypeSet types;
};

/// The feature of a drawn entry: `true` in the column of each type it has,
/// and, for P with the property, `false` in the `active` column when the
/// site is not current.
template <io::CatalogProvider P>
[[nodiscard]] io::PointFeature feature_of(const Drawn<P>& drawn,
                                          std::chrono::sys_days generated) {
  const io::CatalogEntry<P>& entry = drawn.entry.get();
  const std::span<const core::StationType> columns =
      core::station_types_of<P>();
  io::PropertyValues values{};
  std::ranges::transform(columns, values.begin(),
                         [&drawn](core::StationType t) -> std::optional<bool> {
                           if (drawn.types.contains(t)) {
                             return true;
                           }
                           return std::nullopt;
                         });
  if constexpr (has_active_property<P>) {
    if (not core::usgs_site_current(entry.caps, generated)) {
      values[columns.size()] = false;
    }
  }
  return {.location = entry.station.location, .values = values};
}

}  // namespace

namespace detail {

struct PayloadBuilder {
  template <io::CatalogProvider P>
  [[nodiscard]] static BuiltPayload build(const io::Catalog<P>& catalog) {
    const auto drawn =
        core::to_vector(catalog.entries() |
                        std::views::transform([](const io::CatalogEntry<P>& e) {
                          return Drawn<P>{.entry = std::cref(e),
                                          .types = core::station_types(e.caps)};
                        }) |
                        std::views::filter([](const Drawn<P>& d) {
                          return not d.types.empty();
                        }));
    const auto generated =
        std::chrono::floor<std::chrono::days>(catalog.header().generated);

    const auto features = core::to_vector(
        drawn | std::views::transform([generated](const Drawn<P>& d) {
          return feature_of(d, generated);
        }));
    const auto locations = core::to_vector(
        features | std::views::transform(&io::PointFeature::location));
    // Only values the schema has columns for are present (feature_of), so
    // formatting cannot fail.
    return BuiltPayload{
        .geojson = io::format_point_features(schema_of<P>(), features).value(),
        .payload = StationPayload{
            core::PointIndex::build(locations),
            core::to_vector(
                drawn | std::views::transform([](const Drawn<P>& d) {
                  return PayloadStation{.ref = StationRef{CatalogRef<P>{
                                            .id = d.entry.get().station.id}},
                                        .types = d.types};
                }))}};
  }
};

}  // namespace detail

BuiltPayload build_station_payload(
    const io::Catalog<core::provider::Coops>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

BuiltPayload build_station_payload(
    const io::Catalog<core::provider::Usgs>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

BuiltPayload build_station_payload(
    const io::Catalog<core::provider::Ndbc>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

}  // namespace mov::view
