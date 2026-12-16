// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/selection.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
namespace cu = core::usgs;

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

/// An area's candidate: a station of any of the types it takes. One that
/// does not offer the request is counted under the first of those types.
template <io::CatalogProvider P>
class AreaFilter {
 public:
  AreaFilter(const OfferCheck<P>& offers, core::TypeSet types)
      : offers_{&offers}, types_{types} {}

  /// Whether the area takes the entry; false for one it counts in `out`.
  [[nodiscard]] bool takes(const io::CatalogEntry<P>& entry,
                           NotOffered& out) const {
    const core::TypeSet taken = core::station_types(entry.caps) & types_;
    if (taken.empty()) {
      return false;
    }
    if ((*offers_)(entry)) {
      return true;
    }
    const auto first = std::ranges::find_if(
        core::every_station_type,
        [&](core::StationType t) { return taken.contains(t); });
    ++out.by_type.at(static_cast<std::size_t>(
        std::ranges::distance(core::every_station_type.begin(), first)));
    return false;
  }

 private:
  const OfferCheck<P>* offers_;
  core::TypeSet types_;
};

template <io::CatalogProvider P>
Selected<P> in_box(const io::Catalog<P>& catalog, const BoundingBox& box,
                   const AreaFilter<P>& filter) {
  Selected<P> out;
  for (const io::CatalogEntry<P>& entry : catalog.entries()) {
    if (box.contains(entry.station.location) and
        filter.takes(entry, out.not_offered)) {
      out.entries.push_back(entry);
    }
  }
  return out;
}

template <io::CatalogProvider P>
Selected<P> nearest(const io::Catalog<P>& catalog, const Near& near,
                    const AreaFilter<P>& filter) {
  // The nearest offered entry; of equally near ones, the first in the
  // catalog (by id).
  struct Candidate {
    core::Length distance{};
    std::size_t position{};
  };
  Selected<P> out;
  std::optional<Candidate> best;
  const auto entries = catalog.entries();
  for (std::size_t position = 0; position < entries.size(); ++position) {
    const io::CatalogEntry<P>& entry = entries[position];
    const core::Length d = core::distance(near.point, entry.station.location);
    if (near.radius and d > *near.radius) {
      continue;
    }
    if (not filter.takes(entry, out.not_offered)) {
      continue;
    }
    if (not best or
        std::pair{d, position} < std::pair{best->distance, best->position}) {
      best = Candidate{.distance = d, .position = position};
    }
  }
  if (best) {
    out.entries.push_back(entries[best->position]);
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
    why += std::format(" (it serves {})",
                       core::joined(served_datum_names(entry.caps), ", "));
  }
  return std::unexpected{std::move(why)};
}

/// The parameters of the map filter (decision 33): the catalog holds every
/// instantaneous series of these, so it answers for them.
bool catalog_decides(const cu::ParameterCode& parameter) {
  return std::ranges::contains(cu::map_parameters, parameter);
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
    const OfferCheck<P>& offers, core::TypeSet types,
    std::string_view catalog_name, HelpTopic topic) {
  const AreaFilter<P> area{offers, types};
  return std::visit(
      core::Overloaded{
          [&](const StationList<P>& list) {
            return named(catalog, list, offers, catalog_name, topic);
          },
          [&](const BoundingBox& box)
              -> std::expected<Selected<P>, UsageError> {
            return in_box(catalog, box, area);
          },
          [&](const Near& near) -> std::expected<Selected<P>, UsageError> {
            return nearest(catalog, near, area);
          }},
      selection);
}

std::string by_type_text(const NotOffered& left_out) {
  return core::joined(
      std::views::zip(core::every_station_type, left_out.by_type) |
          std::views::filter(
              [](const auto& row) { return std::get<1>(row) > 0; }),
      ", ", [](std::string& out, const auto& row) {
        std::format_to(std::back_inserter(out), "{} {}",
                       core::to_token(std::get<0>(row)), std::get<1>(row));
      });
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
    const OfferCheck<Coops>&, core::TypeSet, std::string_view, HelpTopic);
template std::expected<StationList<Usgs>, StationsFileError>
    parse_stations_file<Usgs>(std::string_view);
template std::expected<Selected<Usgs>, UsageError> select_stations<Usgs>(
    const io::Catalog<Usgs>&, const ResolvedSelection<Usgs>&,
    const OfferCheck<Usgs>&, core::TypeSet, std::string_view, HelpTopic);
template std::expected<StationList<Ndbc>, StationsFileError>
    parse_stations_file<Ndbc>(std::string_view);
template std::expected<Selected<Ndbc>, UsageError> select_stations<Ndbc>(
    const io::Catalog<Ndbc>&, const ResolvedSelection<Ndbc>&,
    const OfferCheck<Ndbc>&, core::TypeSet, std::string_view, HelpTopic);

}  // namespace mov::cli
