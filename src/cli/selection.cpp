// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/selection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
namespace cu = core::usgs;

constexpr double earth_radius_km = 6371.0;

double radians(double degrees) noexcept {
  return degrees * std::numbers::pi / 180.0;
}

template <io::CatalogProvider P>
std::expected<Selected<P>, UsageError> named(const io::Catalog<P>& catalog,
                                             const StationList<P>& list,
                                             const OfferCheck<P>& offers,
                                             std::string_view catalog_name,
                                             HelpTopic topic) {
  Selected<P> out;
  for (const core::StationId<P>& id : list.ids) {
    const io::CatalogEntry<P>* entry = catalog.find(id);
    if (entry == nullptr) {
      return std::unexpected{UsageError{.code = UsageErrc::not_in_catalog,
                                        .subject = std::string{id.value()},
                                        .expected = std::string{catalog_name},
                                        .topic = topic}};
    }
    if (auto offered = offers(*entry); not offered) {
      return std::unexpected{UsageError{.code = UsageErrc::not_offered,
                                        .subject = std::string{id.value()},
                                        .expected = std::move(offered).error(),
                                        .topic = topic}};
    }
    out.entries.push_back(*entry);
  }
  return out;
}

template <io::CatalogProvider P>
Selected<P> in_box(const io::Catalog<P>& catalog, const BoundingBox& box,
                   const OfferCheck<P>& offers) {
  Selected<P> out;
  for (const io::CatalogEntry<P>& entry : catalog.entries()) {
    if (not box.contains(entry.station.location)) {
      continue;
    }
    if (offers(entry)) {
      out.entries.push_back(entry);
    } else {
      ++out.not_offered;
    }
  }
  return out;
}

template <io::CatalogProvider P>
Selected<P> nearest(const io::Catalog<P>& catalog, const Near& near,
                    const OfferCheck<P>& offers) {
  Selected<P> out;
  const io::CatalogEntry<P>* best = nullptr;
  double best_km = 0.0;
  for (const io::CatalogEntry<P>& entry : catalog.entries()) {
    const double km = distance_km(near.point, entry.station.location);
    if (near.radius_km and km > *near.radius_km) {
      continue;
    }
    if (not offers(entry)) {
      ++out.not_offered;
      continue;
    }
    // Ties keep the first by id (the catalog's order).
    if (best == nullptr or km < best_km) {
      best = &entry;
      best_km = km;
    }
  }
  if (best != nullptr) {
    out.entries.push_back(*best);
  }
  return out;
}

std::expected<void, std::string> coops_offer(
    const io::CatalogEntry<Coops>& entry, const CoopsChoice& choice) {
  const auto offered = core::offered(entry.caps, choice.product());
  if (offered) {
    return {};
  }
  std::string why{describe(offered.error())};
  if (offered.error() == core::coops::NotOffered::datum) {
    std::string served;
    for (const std::string_view name : served_datum_names(entry.caps)) {
      served += served.empty() ? "" : ", ";
      served += name;
    }
    why += std::format(" (it serves {})", served);
  }
  return std::unexpected{std::move(why)};
}

/// The parameters of the map filter (decision 33): the catalog holds every
/// instantaneous series of these, so it answers for them.
bool catalog_decides(const cu::ParameterCode& parameter) {
  constexpr std::array<std::string_view, 4> map_parameters{"00060", "00065",
                                                           "62620", "62619"};
  return std::ranges::find(map_parameters, parameter.view()) !=
         map_parameters.end();
}

std::expected<void, std::string> usgs_offer(const io::CatalogEntry<Usgs>& entry,
                                            const UsgsQuery& query) {
  const auto* continuous = std::get_if<UsgsContinuousQuery>(&query);
  if (continuous == nullptr) {
    return {};  // daily series are not in the catalog
  }
  const auto* by_parameter = std::get_if<cu::ByParameter>(&continuous->series);
  if (by_parameter == nullptr or not catalog_decides(by_parameter->parameter)) {
    return {};  // a series by id, or a parameter outside the map filter
  }
  const cu::Request request = cu::Continuous{.station = entry.station.id,
                                             .series = continuous->series,
                                             .range = continuous->range};
  const auto offered = core::offered(entry.caps, request);
  if (offered) {
    return {};
  }
  return std::unexpected{std::string{describe(offered.error())}};
}

}  // namespace

double distance_km(const core::Location& a, const core::Location& b) noexcept {
  const double dlat = radians(b.lat() - a.lat());
  const double dlon = radians(b.lon() - a.lon());
  const double h = (std::sin(dlat / 2) * std::sin(dlat / 2)) +
                   (std::cos(radians(a.lat())) * std::cos(radians(b.lat())) *
                    std::sin(dlon / 2) * std::sin(dlon / 2));
  return 2.0 * earth_radius_km * std::asin(std::sqrt(std::min(1.0, h)));
}

UsageError usage_error(const StationsFileError& error,
                       const std::filesystem::path& file, HelpTopic topic) {
  std::string why;
  switch (error.code) {
    case StationsFileErrc::bad_id:
      why = std::format("line {} is not a station id of the provider",
                        error.line);
      break;
    case StationsFileErrc::repeated_id:
      why = std::format("line {} names a station given before", error.line);
      break;
    case StationsFileErrc::empty:
      why = "it names no station (one id per line, '#' starts a comment)";
      break;
  }
  return UsageError{.code = UsageErrc::bad_value,
                    .subject = "--stations-file",
                    .expected = std::move(why),
                    .value = printable_path(file),
                    .topic = topic};
}

template <io::CatalogProvider P>
std::expected<StationList<P>, StationsFileError> parse_stations_file(
    std::string_view text) {
  constexpr std::string_view bom{"\xEF\xBB\xBF"};  // as some editors save
  if (text.starts_with(bom)) {
    text.remove_prefix(bom.size());
  }
  StationList<P> out;
  std::unordered_set<std::string> seen;  // the ids as made (normalized)
  std::size_t line_number = 0;
  for (const auto line : std::views::split(text, '\n')) {
    ++line_number;
    const std::string_view trimmed =
        core::ascii::trim(std::string_view{line.begin(), line.end()});
    if (trimmed.empty() or trimmed.starts_with('#')) {
      continue;
    }
    auto id = core::StationId<P>::make(trimmed);
    if (not id) {
      return std::unexpected{StationsFileError{.code = StationsFileErrc::bad_id,
                                               .line = line_number}};
    }
    if (not seen.emplace(id->value()).second) {
      return std::unexpected{StationsFileError{
          .code = StationsFileErrc::repeated_id, .line = line_number}};
    }
    out.ids.push_back(*std::move(id));
  }
  if (out.ids.empty()) {
    return std::unexpected{
        StationsFileError{.code = StationsFileErrc::empty, .line = 0}};
  }
  return out;
}

template <io::CatalogProvider P>
std::expected<Selected<P>, UsageError> select_stations(
    const io::Catalog<P>& catalog, const ResolvedSelection<P>& selection,
    const OfferCheck<P>& offers, std::string_view catalog_name,
    HelpTopic topic) {
  return std::visit(
      core::Overloaded{
          [&](const StationList<P>& list) {
            return named(catalog, list, offers, catalog_name, topic);
          },
          [&](const BoundingBox& box)
              -> std::expected<Selected<P>, UsageError> {
            return in_box(catalog, box, offers);
          },
          [&](const Near& near) -> std::expected<Selected<P>, UsageError> {
            return nearest(catalog, near, offers);
          }},
      selection);
}

OfferCheck<Coops> offer_check(const CoopsChoice& choice) {
  return [choice](const io::CatalogEntry<Coops>& entry) {
    return coops_offer(entry, choice);
  };
}

OfferCheck<Usgs> offer_check(const UsgsQuery& query) {
  return [query](const io::CatalogEntry<Usgs>& entry) {
    return usgs_offer(entry, query);
  };
}

OfferCheck<Ndbc> offer_check(const NdbcFetch& /*fetch*/) {
  return offers_anything<Ndbc>();
}

template std::expected<StationList<Coops>, StationsFileError>
    parse_stations_file<Coops>(std::string_view);
template std::expected<Selected<Coops>, UsageError> select_stations<Coops>(
    const io::Catalog<Coops>&, const ResolvedSelection<Coops>&,
    const OfferCheck<Coops>&, std::string_view, HelpTopic);
template std::expected<StationList<Usgs>, StationsFileError>
    parse_stations_file<Usgs>(std::string_view);
template std::expected<Selected<Usgs>, UsageError> select_stations<Usgs>(
    const io::Catalog<Usgs>&, const ResolvedSelection<Usgs>&,
    const OfferCheck<Usgs>&, std::string_view, HelpTopic);
template std::expected<StationList<Ndbc>, StationsFileError>
    parse_stations_file<Ndbc>(std::string_view);
template std::expected<Selected<Ndbc>, UsageError> select_stations<Ndbc>(
    const io::Catalog<Ndbc>&, const ResolvedSelection<Ndbc>&,
    const OfferCheck<Ndbc>&, std::string_view, HelpTopic);

}  // namespace mov::cli
