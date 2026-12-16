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

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/geojson.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::view {

namespace {

// Every type token is a property name, so the schema below always builds.
static_assert(std::ranges::all_of(
    core::station_type_table, [](const core::StationTypeInfo& row) {
      return io::PropertyName::make(row.token).has_value();
    }));

/// The property a USGS site that is not current carries, as `false`.
constexpr std::string_view active_property = "active";

/// Whether P's features carry the `active` property (decision 33's ended
/// series are USGS's).
template <io::CatalogProvider P>
constexpr bool has_active_property = std::same_as<P, core::provider::Usgs>;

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
  return io::PropertySchema::make(names).value();  // at most 8 unique names
}

/// The `active` value of an entry: false for a USGS site that is not
/// current, else absent.
template <io::CatalogProvider P>
[[nodiscard]] std::optional<bool> active_value(
    [[maybe_unused]] const io::CatalogEntry<P>& entry,
    [[maybe_unused]] std::chrono::sys_days generated) {
  if constexpr (has_active_property<P>) {
    if (not usgs_site_current(entry.caps, generated)) {
      return false;
    }
  }
  return std::nullopt;
}

template <io::CatalogProvider P>
[[nodiscard]] io::PointFeature feature_of(const io::CatalogEntry<P>& entry,
                                          std::chrono::sys_days generated) {
  const std::span<const core::StationType> columns =
      core::station_types_of<P>();
  const core::TypeSet types = core::station_types(entry.caps);
  io::PropertyValues values{};
  std::ranges::transform(columns, values.begin(),
                         [&types](core::StationType t) -> std::optional<bool> {
                           if (types.contains(t)) {
                             return true;
                           }
                           return std::nullopt;
                         });
  values[columns.size()] = active_value(entry, generated);
  return {.location = entry.station.location, .values = values};
}

}  // namespace

namespace detail {

struct PayloadBuilder {
  template <io::CatalogProvider P>
  [[nodiscard]] static StationPayload build(const io::Catalog<P>& catalog) {
    using Entry = io::CatalogEntry<P>;
    const auto drawn = core::to_vector(
        catalog.entries() | std::views::filter([](const Entry& e) {
          return not core::station_types(e.caps).empty();
        }) |
        std::views::transform([](const Entry& e) { return std::cref(e); }));
    const auto entries =
        drawn | std::views::transform(
                    [](std::reference_wrapper<const Entry> e) -> const Entry& {
                      return e.get();
                    });
    const auto generated =
        std::chrono::floor<std::chrono::days>(catalog.header().generated);

    const auto features = core::to_vector(
        entries | std::views::transform([generated](const Entry& e) {
          return feature_of(e, generated);
        }));
    const auto locations = core::to_vector(
        features | std::views::transform(&io::PointFeature::location));
    // Only values the schema has columns for are present (feature_of), so
    // formatting cannot fail.
    return StationPayload{
        io::format_point_features(schema_of<P>(), features).value(),
        core::PointIndex::build(locations),
        core::to_vector(entries | std::views::transform([](const Entry& e) {
                          return StationRef{CatalogRef<P>{.id = e.station.id}};
                        })),
        core::to_vector(entries | std::views::transform([](const Entry& e) {
                          return core::station_types(e.caps);
                        }))};
  }
};

}  // namespace detail

bool usgs_site_current(const core::Capabilities<core::provider::Usgs>& caps,
                       std::chrono::sys_days generated) noexcept {
  const std::chrono::sys_days oldest = generated - usgs_current_within;
  return std::ranges::any_of(caps.series.items(),
                             [oldest](const core::usgs::SeriesInfo& s) {
                               const auto last = s.validity.last();
                               return not last or *last >= oldest;
                             });
}

StationPayload build_station_payload(
    const io::Catalog<core::provider::Coops>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

StationPayload build_station_payload(
    const io::Catalog<core::provider::Usgs>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

StationPayload build_station_payload(
    const io::Catalog<core::provider::Ndbc>& catalog) {
  return detail::PayloadBuilder::build(catalog);
}

}  // namespace mov::view
