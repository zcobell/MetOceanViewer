// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which stations a network command runs for (docs/providers-design.md
// section 9.1): a selection against the station catalog and the
// request. Named stations (`--station`, `--stations-file`) must be in the
// catalog and offer the request, or the run is a usage error before any
// network; an area (`--bbox`, `--near`) selects among the stations that
// offer it and counts the others. Pure, over values.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

enum class StationsFileErrc : std::uint8_t {
  /// A line that is not a station id of the provider.
  bad_id,
  /// An id given twice.
  repeated_id,
  /// No id at all.
  empty,
};

struct StationsFileError {
  StationsFileErrc code;
  /// 1-based; 0 for `empty`.
  std::size_t line{0};
  friend constexpr bool operator==(StationsFileError,
                                   StationsFileError) = default;
};

/// The ids of a stations file's text: one per line, surrounding white space
/// trimmed; blank lines and lines starting with `#` skipped.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<StationList<P>, StationsFileError>
parse_stations_file(std::string_view text);

/// The stations file's problem as a usage error of --stations-file, with
/// the help of the command that read it.
[[nodiscard]] UsageError usage_error(const StationsFileError& error,
                                     const std::filesystem::path& file,
                                     HelpTopic topic);

/// A selection whose stations file has been read.
template <io::CatalogProvider P>
using ResolvedSelection = std::variant<StationList<P>, BoundingBox, Near>;

/// Whether a catalog entry offers the request: nothing, or why not as a
/// phrase. An entry whose catalog cannot tell (USGS series outside the map
/// filter, daily values, a series by id) offers it: the fetch's resolution
/// decides (docs/providers-design.md section 3.7).
template <io::CatalogProvider P>
using OfferCheck =
    std::function<std::expected<void, std::string>(const io::CatalogEntry<P>&)>;

/// The stations of an area left out because they do not offer the request,
/// counted by station type (decision 90): each station under the first of
/// its types the area takes, in table order (core::every_station_type).
struct NotOffered {
  /// Indexed by the type's position in core::every_station_type.
  std::array<std::size_t, core::every_station_type.size()> by_type{};
  [[nodiscard]] std::size_t total() const noexcept {
    return std::reduce(by_type.begin(), by_type.end(), std::size_t{0});
  }
  friend constexpr bool operator==(const NotOffered&,
                                   const NotOffered&) = default;
};

/// The counts of `left_out` in table order, each as `TOKEN COUNT` (the
/// `--type` token), separated by ", ": "predictions 284, water_level 23".
[[nodiscard]] std::string by_type_text(const NotOffered& left_out);

/// What a selection chose: the entries, in the order named (a list) or by
/// id (an area), and the stations of the area left out because they do
/// not offer the request.
template <io::CatalogProvider P>
struct Selected {
  std::vector<io::CatalogEntry<P>> entries;
  NotOffered not_offered{};
};

/// The selection's stations. A named station the catalog does not list is
/// not_in_catalog (`catalog_name` says which catalog), one that does not
/// offer the request not_offered, both with HelpTopic `topic`; its types
/// do not matter. An area takes the stations of any of `types` and never
/// fails: it may select nothing.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<Selected<P>, UsageError> select_stations(
    const io::Catalog<P>& catalog, const ResolvedSelection<P>& selection,
    const OfferCheck<P>& offers, core::TypeSet types,
    std::string_view catalog_name, HelpTopic topic);

/// The offer checks of each provider's request.
[[nodiscard]] OfferCheck<core::provider::Coops> offer_check(
    const CoopsChoice& choice);
[[nodiscard]] OfferCheck<core::provider::Usgs> offer_check(
    const UsgsQuery& query);
[[nodiscard]] OfferCheck<core::provider::Ndbc> offer_check(
    const NdbcFetch& fetch);
/// A plain gauge offers each of `wanted` (each station its first series when
/// absent), and one of them can be put on `datum` when that is given.
[[nodiscard]] std::expected<void, std::string> gauge_offer(
    const core::gauge::OfferedSet& offered,
    const std::optional<core::gauge::SeriesKeys>& wanted,
    std::optional<core::VerticalDatum> datum);
template <core::PlainGauge P>
[[nodiscard]] OfferCheck<P> offer_check(const GaugeFetch<P>& fetch) {
  return [series = fetch.series,
          datum = fetch.datum](const io::CatalogEntry<P>& entry) {
    return gauge_offer(entry.caps.series, series, datum);
  };
}
/// For `stations list`: every station offers it.
template <io::CatalogProvider P>
[[nodiscard]] OfferCheck<P> offers_anything() {
  return [](const io::CatalogEntry<P>&) -> std::expected<void, std::string> {
    return {};
  };
}

}  // namespace mov::cli
