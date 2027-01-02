// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/selection.hpp"

#include <algorithm>
#include <array>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/fetched.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "selection_templates.hpp"

namespace mov::cli {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
namespace cu = core::usgs;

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

std::string by_type_text(const NotOffered& left_out) {
  return core::joined(
      std::views::zip(core::every_station_type, left_out.by_type) |
          std::views::filter(
              [](const auto& row) { return std::get<1>(row) > 0; }),
      ", ", [](std::string& out, const auto& row) {
        std::format_to(std::back_inserter(out), "{} {}",
                       core::name_of(std::get<0>(row)), std::get<1>(row));
      });
}

std::expected<void, std::string> gauge_offer(
    const core::gauge::OfferedSet& offered,
    const std::optional<core::gauge::SeriesKeys>& wanted,
    std::optional<core::VerticalDatum> datum) {
  const auto series = wanted_series(offered, wanted);
  if (not series) {
    return std::unexpected{std::format(
        "the station has no series '{}' (it offers {})",
        printable(series.error().view()),
        core::joined(
            offered.view() |
                std::views::transform([](const core::gauge::OfferedSeries& s) {
                  return printable(s.key.view());
                }),
            ", "))};
  }
  if (not datum) {
    return {};
  }
  const auto is_height = [](const core::gauge::OfferedSeries* s) {
    return s->zero.has_value();
  };
  if (std::ranges::none_of(*series, is_height)) {
    return std::unexpected{
        std::string{"no series asked for is a height above a datum"}};
  }
  // A zero whose height the catalog does not know can come with its data.
  const bool reached =
      std::ranges::any_of(*series, [&](const core::gauge::OfferedSeries* s) {
        return s->zero and
               (s->zero->reaches(*datum) or
                *s->zero == core::gauge::Zero::unknown(s->zero->native()));
      });
  if (not reached) {
    return std::unexpected{
        std::format("the height of its zero above {} is not known",
                    core::to_string(*datum))};
  }
  return {};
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
