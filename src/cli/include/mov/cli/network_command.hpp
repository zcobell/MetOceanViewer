// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The commands that use the network, `fetch` and `stations`, as typed
// values (docs/providers-design.md section 9.1, docs/cli.md). to_command
// makes them, Qt-free; the Qt build runs them (mov/cli/qt/runner.hpp).
// What needs the station catalog (whether a station is listed and offers
// the request) is checked once the catalog is loaded, before any request
// for data, and is a usage error as well.

#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/steps.hpp"

namespace mov::cli {

// ---- outputs ----------------------------------------------------------------

/// The series formats `convert` and `fetch` write.
enum class OutputFormat : std::uint8_t { netcdf, imeds, csv, json };

/// The text formats among them: the ones that can go to standard output.
enum class TextFormat : std::uint8_t { imeds, csv, json };

/// The text format an output format is, or nullopt for station netCDF
/// (binary).
[[nodiscard]] std::optional<TextFormat> text_format(OutputFormat format);

/// A file, written atomically: the target is either untouched or complete.
struct FileOutput {
  std::filesystem::path path;
  OutputFormat format;
  friend bool operator==(const FileOutput&, const FileOutput&) = default;
};

/// Standard output (`-o -`), buffered whole and written only on success.
/// Station netCDF is binary and cannot go there, so the type holds a text
/// format only.
struct StdoutOutput {
  TextFormat format;
  friend constexpr bool operator==(const StdoutOutput&,
                                   const StdoutOutput&) = default;
};

using Output = std::variant<FileOutput, StdoutOutput>;

// ---- selections -------------------------------------------------------------

/// The word that names a network on the command line: its token, and "coops"
/// for short.
[[nodiscard]] constexpr std::string_view network_word(
    core::DataSource network) noexcept {
  return network == core::DataSource::noaa_coops ? "coops"
                                                 : core::to_token(network);
}

/// The words of the networks the program serves, in the order of
/// core::Networks.
inline constexpr auto network_words = []<class... P>(core::TypeList<P...>) {
  return std::array{network_word(P::source)...};
}(core::Networks{});

/// network_words for a sentence: "coops, usgs or ndbc".
[[nodiscard]] std::string network_choices();

/// `--bbox W,S,E,N` in degrees: west < east within [-180, 180], south <
/// north within [-90, 90]; edges included. A box does not cross the
/// antimeridian.
class BoundingBox {
 public:
  [[nodiscard]] static std::optional<BoundingBox> make(double west,
                                                       double south,
                                                       double east,
                                                       double north) noexcept;
  [[nodiscard]] bool contains(const core::Location& p) const noexcept;
  friend constexpr bool operator==(BoundingBox, BoundingBox) = default;

 private:
  constexpr BoundingBox(double west, double south, double east,
                        double north) noexcept
      : west_{west}, south_{south}, east_{east}, north_{north} {}
  double west_;
  double south_;
  double east_;
  double north_;
};

/// `--near LON,LAT[,KM]`: the one station nearest the point (great-circle
/// distance, core::distance), within `radius` when given.
struct Near {
  core::Location point;
  std::optional<core::Length> radius{};
  friend constexpr bool operator==(const Near&, const Near&) = default;
};

/// `--stations-file F`: one id per line (blank lines and `#` comments
/// skipped), read once the command runs.
struct StationsFile {
  std::filesystem::path path;
  friend bool operator==(const StationsFile&, const StationsFile&) = default;
};

/// `--station ID[,ID...]`: distinct ids of one provider, in that order.
template <core::Provider P>
struct StationList {
  std::vector<core::StationId<P>> ids;
  friend bool operator==(const StationList&, const StationList&) = default;
};

/// Which stations: named (`--station`, `--stations-file`), which must be in
/// the catalog and offer the request, or an area (`--bbox`, `--near`),
/// which selects among the stations that offer it.
template <core::Provider P>
using Selection = std::variant<StationList<P>, StationsFile, BoundingBox, Near>;

// ---- what each provider is asked for ----------------------------------------

/// Which column of CO-OPS wind a wind_* product keeps.
enum class WindComponent : std::uint8_t { speed, direction, gust };

/// What `fetch coops` asks for: a CO-OPS product and, for the wind
/// products, which of its three columns to keep. Made only by the product
/// rule table (coops_products.hpp), so wind always names its column and no
/// other product does.
class CoopsChoice {
 public:
  /// A product other than wind; nullopt for Meteorological wind.
  [[nodiscard]] static std::optional<CoopsChoice> of(
      core::coops::Product product);
  /// Wind at `interval`, keeping `component`.
  [[nodiscard]] static CoopsChoice wind(core::coops::MetInterval interval,
                                        WindComponent component);

  [[nodiscard]] const core::coops::Product& product() const& noexcept {
    return product_;
  }
  [[nodiscard]] const core::coops::Product& product() const&& = delete;
  [[nodiscard]] std::optional<WindComponent> wind_component() const noexcept {
    return wind_;
  }
  friend constexpr bool operator==(const CoopsChoice&,
                                   const CoopsChoice&) = default;

 private:
  CoopsChoice(core::coops::Product product,
              std::optional<WindComponent> wind) noexcept
      : product_{product}, wind_{wind} {}
  core::coops::Product product_;
  std::optional<WindComponent> wind_;
};

struct CoopsFetch {
  Selection<core::provider::Coops> selection;
  /// `--type` (decision 90): an area selects among the stations of any of
  /// these types (all of the provider's when not given); named stations
  /// take no `--type`.
  core::TypeSet types = core::every_type_of<core::provider::Coops>();
  CoopsChoice choice;
  core::TimeRange range;
  friend bool operator==(const CoopsFetch&, const CoopsFetch&) = default;
};

/// Instantaneous values (`--parameter` or `--series`, `--start`/`--end`).
struct UsgsContinuousQuery {
  std::variant<core::usgs::ByParameter, core::usgs::ByTimeSeries> series;
  core::TimeRange range;
  friend bool operator==(const UsgsContinuousQuery&,
                         const UsgsContinuousQuery&) = default;
};

/// Daily values (`--daily`): local calendar days, never instants (D34).
struct UsgsDailyQuery {
  std::variant<core::usgs::DailyByParameter, core::usgs::ByTimeSeries> series;
  core::DayRange days;
  friend bool operator==(const UsgsDailyQuery&,
                         const UsgsDailyQuery&) = default;
};

using UsgsQuery = std::variant<UsgsContinuousQuery, UsgsDailyQuery>;

struct UsgsFetch {
  Selection<core::provider::Usgs> selection;
  /// `--type` (decision 90): an area selects among the stations of any of
  /// these types (all of the provider's when not given); named stations
  /// take no `--type`.
  core::TypeSet types = core::every_type_of<core::provider::Usgs>();
  UsgsQuery query;
  friend bool operator==(const UsgsFetch&, const UsgsFetch&) = default;
};

struct NdbcFetch {
  Selection<core::provider::Ndbc> selection;
  /// `--type` (decision 90): an area selects among the stations of any of
  /// these types (all of the provider's when not given); named stations
  /// take no `--type`.
  core::TypeSet types = core::every_type_of<core::provider::Ndbc>();
  core::TimeRange range;
  /// The standard-met columns to keep, by quantity, in the order given;
  /// empty: every column the files have.
  std::vector<core::QuantityId> columns;
  friend bool operator==(const NdbcFetch&, const NdbcFetch&) = default;
};

/// What a plain gauge network is asked for.
template <core::PlainGauge P>
struct GaugeFetch {
  Selection<P> selection;
  /// As the others': an area's candidates.
  core::TypeSet types = core::every_type_of<P>();
  /// `--series`, by the network's keys; absent: each station's first.
  std::optional<core::gauge::SeriesKeys> series{};
  /// `--datum`: the heights on this one; absent: as the network gives them.
  std::optional<core::VerticalDatum> datum{};
  core::TimeRange range;
  friend bool operator==(const GaugeFetch&, const GaugeFetch&) = default;
};

namespace detail {

template <class P>
struct FetchOf;
template <>
struct FetchOf<core::provider::Coops> {
  using type = CoopsFetch;
};
template <>
struct FetchOf<core::provider::Usgs> {
  using type = UsgsFetch;
};
template <>
struct FetchOf<core::provider::Ndbc> {
  using type = NdbcFetch;
};
template <core::PlainGauge P>
struct FetchOf<P> {
  using type = GaugeFetch<P>;
};

template <class P>
using FetchFor = typename FetchOf<P>::type;

}  // namespace detail

/// What `fetch` asks for, in the order of core::Networks.
using FetchTarget =
    core::apply_types<core::map_types<core::Networks, detail::FetchFor>,
                      std::variant>;

// ---- options of the network commands ---------------------------------------

/// What the network commands share. Absent means "not given".
struct NetworkRunOptions {
  /// `--catalog FILE`: the station catalog to select from, instead of the
  /// one compiled in (or its newer cache).
  std::optional<std::filesystem::path> catalog{};
  /// `--partial`: lenient (a failed unit is a gap and a warning; exit 4).
  fetch::Strictness strictness{fetch::Strictness::strict};
  /// `--timeout SECONDS`: each station's fetch, from its start.
  std::optional<std::chrono::seconds> timeout{};
  /// `--api-key-file FILE` (USGS): wins over MOV_USGS_API_KEY.
  std::optional<std::filesystem::path> api_key_file{};
  /// `--record-cassette DIR`: every exchange, recorded keyless for the
  /// FakeTransport tests (docs/providers-design.md section 10.2).
  std::optional<std::filesystem::path> record_cassette{};
  friend bool operator==(const NetworkRunOptions&,
                         const NetworkRunOptions&) = default;
};

/// The word of `--units` for a system: "metric" or "english".
[[nodiscard]] constexpr std::string_view unit_system_word(
    core::UnitSystem system) noexcept {
  switch (system) {
    case core::UnitSystem::metric:
      break;
    case core::UnitSystem::english:
      return "english";
  }
  return "metric";
}

/// `--dry-run`: print the planned requests; no network, nothing written.
struct DryRun {
  friend constexpr bool operator==(DryRun, DryRun) = default;
};

/// The default of `--max-samples`: 2^25 samples, about 800 MB at 24 bytes
/// each (docs/providers-design.md section 9.2).
inline constexpr std::uint64_t default_max_samples = std::uint64_t{1} << 25;

/// `fetch --progress[=always|auto|never]`: whether "n of m requests" lines go
/// to standard error. automatic: only when standard error is a terminal.
enum class ProgressMode : std::uint8_t { never, automatic, always };

/// `metocean-data fetch NETWORK SELECTION ...`.
struct FetchCommand {
  FetchTarget target;
  /// Where the data goes, or a dry run (which still checks `-o` when given).
  std::variant<Output, DryRun> destination;
  NetworkRunOptions network{};
  /// The plan's estimate of samples above which the run is refused.
  std::uint64_t max_samples{default_max_samples};
  /// `--units metric|english` (decision 42): every series converted to the
  /// system's unit of its family; absent, each keeps the provider's unit.
  std::optional<core::UnitSystem> units{};
  /// `--progress`; absent: never.
  ProgressMode progress{ProgressMode::never};
  friend bool operator==(const FetchCommand&, const FetchCommand&) = default;
};

/// How `stations list` and `stations show` print.
enum class ListFormat : std::uint8_t { text, csv, json };

/// `stations list --provider P [SELECTION] [--type T[,T...]]`: the
/// catalog's stations, all or the selected ones (no request, so every
/// station offers it), of any of `types` (P's types, core::station_types;
/// all of them when `--type` is not given, decision 91).
template <core::Provider P>
struct StationsList {
  std::optional<Selection<P>> selection;
  core::TypeSet types = core::every_type_of<P>();
  ListFormat format;
  friend bool operator==(const StationsList&, const StationsList&) = default;
};

/// `stations show --provider P --station ID`.
template <core::Provider P>
struct StationsShow {
  core::StationId<P> station;
  ListFormat format;
  friend bool operator==(const StationsShow&, const StationsShow&) = default;
};

/// Standard output as a target (`-o -`).
struct ToStdout {
  friend constexpr bool operator==(ToStdout, ToStdout) = default;
};

/// `stations build --provider P -o FILE|-`: the provider's catalog from its
/// station lists (the snapshot files under data/stations/).
struct StationsBuild {
  /// One of core::Networks.
  core::DataSource network;
  std::variant<std::filesystem::path, ToStdout> output;
  friend bool operator==(const StationsBuild&, const StationsBuild&) = default;
};

/// `stations networks`: a line for each network, its word and the token that
/// names its catalog's file.
struct StationsNetworks {
  friend constexpr bool operator==(StationsNetworks,
                                   StationsNetworks) = default;
};

namespace detail {

template <class... P>
[[nodiscard]] consteval auto stations_actions(core::TypeList<P...> /*list*/) {
  return std::type_identity<std::variant<StationsList<P>..., StationsShow<P>...,
                                         StationsBuild, StationsNetworks>>{};
}

}  // namespace detail

using StationsAction =
    typename decltype(detail::stations_actions(core::Networks{}))::type;

struct StationsCommand {
  StationsAction action;
  NetworkRunOptions network{};
  friend bool operator==(const StationsCommand&,
                         const StationsCommand&) = default;
};

/// The commands that use the network.
using NetworkAction = std::variant<FetchCommand, StationsCommand>;

}  // namespace mov::cli
