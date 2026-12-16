// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The station catalog builds (docs/providers-design.md §5.2, §6.7, §7): the
// stages that fetch a provider's station list and build its catalog. Run
// leniently in the background by the app's refresh, and by the CLI's
// `stations build`. The catalog's header (when, from where) is the caller's:
// it comes with the request, so the merge builds the catalog on the pool.

#include <cstdint>
#include <expected>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/plan/usgs.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/usgs.hpp"

namespace mov::fetch::catalog {

using CoopsEntry = io::CatalogEntry<core::provider::Coops>;
using UsgsEntry = io::CatalogEntry<core::provider::Usgs>;
using NdbcEntry = io::CatalogEntry<core::provider::Ndbc>;

/// The catalog of entries under a header: Catalog::make, a repeated station
/// FormatError duplicate_station_id (subject: the id).
template <io::CatalogProvider P>
[[nodiscard]] std::expected<io::Read<io::Catalog<P>>, Error> catalog_of(
    const io::CatalogHeader& header,
    io::Read<std::vector<io::CatalogEntry<P>>> entries) {
  auto catalog = io::Catalog<P>::make(header, std::move(entries.value));
  if (not catalog) {
    return std::unexpected{Error{
        io::FormatError{.code = io::FormatErrc::duplicate_station_id,
                        .subject = std::string{catalog.error().id.value()}}}};
  }
  return io::Read<io::Catalog<P>>{.value = *std::move(catalog),
                                  .warnings = std::move(entries.warnings)};
}

// ---- CO-OPS: the station lists, then each station's datums ----------------

/// A CO-OPS catalog build: every list, under `header`.
struct CoopsRequest {
  io::CatalogHeader header;
  friend bool operator==(const CoopsRequest&, const CoopsRequest&) = default;
};

/// One station list and its request (the unit is its one exchange).
struct ListUnit {
  io::wire::coops::StationList list;
  io::wire::Composed request;
  friend bool operator==(const ListUnit&, const ListUnit&) = default;
};

/// A list read, keyed by the list it is: the water-level, met and air-gap
/// lists give station records, the tide-prediction list prediction stations
/// (their types, and the harmonic ones in no other list).
struct WaterLevelList {
  std::vector<io::wire::coops::StationRecord> records;
  friend bool operator==(const WaterLevelList&,
                         const WaterLevelList&) = default;
};
struct MetList {
  std::vector<io::wire::coops::StationRecord> records;
  friend bool operator==(const MetList&, const MetList&) = default;
};
struct AirGapList {
  std::vector<io::wire::coops::StationRecord> records;
  friend bool operator==(const AirGapList&, const AirGapList&) = default;
};
struct PredictionList {
  std::vector<io::wire::coops::PredictionStation> stations;
  friend bool operator==(const PredictionList&,
                         const PredictionList&) = default;
};
using ListPage =
    std::variant<WaterLevelList, MetList, AirGapList, PredictionList>;

/// The stations the lists give, merged (merge_station_lists), before their
/// datums, and the build's header.
struct ListedStations {
  std::vector<CoopsEntry> entries;
  io::CatalogHeader header;
  friend bool operator==(const ListedStations&,
                         const ListedStations&) = default;
};

/// Stage 1: the four lists (io::wire::coops::every_station_list), one unit
/// each, from the metadata API; a refusal (`{"errorMsg": ...}`) is a
/// ServiceError.
struct CoopsListsSpec {
  using Request = CoopsRequest;
  using Unit = ListUnit;
  using Target = ListUnit;
  using Parsed = ListPage;
  using Part = ListPage;
  using Value = ListedStations;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_metadata;
  }
  [[nodiscard]] static UnitLabel label(const Request& request,
                                       const Unit& unit) noexcept;
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& /*unit*/,
      const UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& part);
  /// The lists merged (io::wire::coops::merge_station_lists, its warnings
  /// kept); a list that failed (lenient) is left out of the merge.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};

/// Stage 2's request (CoopsBind): the listed stations, which are the datums
/// fold's identity, and the header.
struct DatumsRequest {
  std::vector<CoopsEntry> entries;
  io::CatalogHeader header;
  friend bool operator==(const DatumsRequest&, const DatumsRequest&) = default;
};

/// One station's datums.json and its request.
struct DatumsUnit {
  coops::DatumStation station;
  io::wire::Composed request;
  friend bool operator==(const DatumsUnit&, const DatumsUnit&) = default;
};

struct DatumsTarget {
  io::wire::Composed request;
  std::uint32_t index;
  friend bool operator==(const DatumsTarget&, const DatumsTarget&) = default;
};

/// One station's datums.json, read (or none: `"datums": null` and "no
/// data" are a station without datums, not a gap).
struct DatumsPage {
  std::uint32_t index;
  io::wire::coops::StationDatums datums;
  friend bool operator==(const DatumsPage&, const DatumsPage&) = default;
};

/// Stage 2: one datums.json per station (fetch::coops::DatumStation). The
/// value is the catalog: every listed station, each with its datums where
/// they came back (io::wire::coops::with_datums folded over the listed
/// entries), so a station whose datums.json failed (lenient) stays without
/// a table.
struct CoopsDatumsSpec {
  using Request = DatumsRequest;
  using Unit = DatumsUnit;
  using Target = DatumsTarget;
  using Parsed = DatumsPage;
  using Part = DatumsPage;
  using Value = io::CoopsCatalog;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {Target{.request = unit.request, .index = unit.station.index}};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_metadata;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return coops::label(unit.station);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& /*unit*/,
      const UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& /*part*/) noexcept {
    return true;  // a station's datums (a table or none) are its data
  }
  /// The request by value: its entries become the catalog's, so a caller
  /// that moves it in copies none. (A part's datums are a fixed-size value:
  /// moving one would copy it.)
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      Request request, const std::vector<Part>& parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};

/// The listed stations to stage 2's request.
struct CoopsBind {
  [[nodiscard]] static std::expected<DatumsRequest, Failure> bind(
      const CoopsRequest& request, ListedStations listed);
};

// ---- USGS: the map series of every site -------------------------------------

/// A USGS catalog build (catalog_target: the map parameters, decision 33).
struct UsgsRequest {
  io::CatalogHeader header;
  friend bool operator==(const UsgsRequest&, const UsgsRequest&) = default;
};

/// A page of the catalog (a chain of `next` links).
struct UsgsPageUnit {
  usgs::PageUnit<io::wire::Verbatim, NoPosition> page;
  friend bool operator==(const UsgsPageUnit&, const UsgsPageUnit&) = default;
};

struct UsgsTarget {
  io::wire::Target request;
  friend bool operator==(const UsgsTarget&, const UsgsTarget&) = default;
};

/// The pages a catalog may take (one held all 29,017 rows on 2026-10-15).
inline constexpr std::uint32_t max_usgs_catalog_pages = 16;

/// The rows of every page, grouped into sites: a site's name and position
/// are its first row's, its validity unknown (the catalog's series carry
/// theirs), its capabilities the SeriesSet of its rows. A series with
/// neither a first nor a last date is left out (`series_skipped`, subject
/// `no_period`, counted; decision 45), and a site left without series with
/// it (`station_skipped`, subject `no_series`). A site whose rows repeat a
/// series id is left out (`station_skipped`, subject `duplicate_series`,
/// counted).
struct UsgsCatalogSpec {
  using Request = UsgsRequest;
  using Unit = usgs::Spelled<UsgsPageUnit>;
  using Target = UsgsTarget;
  using Parsed = io::wire::usgs::CatalogPage;
  using Part = std::vector<io::wire::usgs::SiteSeries>;
  using Value = io::UsgsCatalog;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {Target{.request = unit.request}};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::usgs;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return CatalogPart{.index = unit.plan.page.guard.taken() - 1};
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first().rows;
  }
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};

/// The sites of the catalog rows (UsgsCatalogSpec's merge), by id.
[[nodiscard]] io::Read<std::vector<UsgsEntry>> group_sites(
    std::vector<io::wire::usgs::SiteSeries> rows);

// ---- NDBC: the active station list ----------------------------------------

struct NdbcRequest {
  io::CatalogHeader header;
  friend bool operator==(const NdbcRequest&, const NdbcRequest&) = default;
};

/// activestations.xml, the one unit and exchange.
struct NdbcUnit {
  io::wire::Composed request;
  friend bool operator==(const NdbcUnit&, const NdbcUnit&) = default;
};

/// Whether a listed station joins the catalog: every station but those
/// that list only a DART feed (`dart="y"` with `met="n"`), which NDBC
/// serves water-column heights only, never standard met (§4.10; owner
/// decision 39). The `met` flag alone is not a filter, nor are all flags
/// "n": 41002 and 42040 say `met="n"` (all four flags "n" on 2026-10-16)
/// and serve standard met files.
[[nodiscard]] bool serves_standard_met(
    const io::wire::ndbc::StationRecord& record) noexcept;

/// activestations.xml, one exchange: the stations serves_standard_met
/// keeps, the others counted (`station_skipped`, subject `dart_only`).
struct NdbcCatalogSpec {
  using Request = NdbcRequest;
  using Unit = NdbcUnit;
  using Target = NdbcUnit;
  using Parsed = std::vector<io::wire::ndbc::StationRecord>;
  using Part = std::vector<io::wire::ndbc::StationRecord>;
  using Value = io::NdbcCatalog;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& /*request*/, core::Time /*now*/) {
    return std::vector<Unit>{
        NdbcUnit{.request = io::wire::ndbc::active_stations_target()}};
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::ndbc;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& /*unit*/) noexcept {
    return CatalogPart{.index = 0};
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& /*unit*/,
      const UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};

static_assert(WireSpec<CoopsListsSpec> and WireSpec<CoopsDatumsSpec> and
              WireSpec<UsgsCatalogSpec> and WireSpec<NdbcCatalogSpec>);

}  // namespace mov::fetch::catalog
