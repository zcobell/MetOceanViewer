// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The station catalog builds (docs/providers-design.md §5.2, §6.7, §7): the
// stages that fetch a provider's station list and build its catalog. Run
// leniently in the background by the app's refresh (which carries the
// CO-OPS datums forward, CarryForward) and by the CLI's `stations build`
// (FullSweep). The catalog's header (when, from where) is the caller's:
// it comes with the request, so the merge builds the catalog on the pool.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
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

/// Every listed station's datums.json: `stations build`, which makes the
/// release snapshots.
struct FullSweep {
  friend constexpr bool operator==(FullSweep, FullSweep) = default;
};

/// A refresh's datums (decision 89): the catalog in use carries its tables
/// forward. datums.json is asked only for a station new to the catalog, one
/// without a table, and one of the refresh's slice (refreshes_datums); any
/// other keeps its current table, and so does an asked one whose
/// datums.json fails. Once a station list is lost, none is asked: the
/// refresh is incomplete anyway. Two are equal when they share the catalog.
class CarryForward {
 public:
  /// `current` is never null (a null one ends the process: std::abort).
  explicit CarryForward(std::shared_ptr<const io::CoopsCatalog> current);
  [[nodiscard]] const io::CoopsCatalog& current() const noexcept {
    return *current_;
  }
  friend bool operator==(const CarryForward&, const CarryForward&) = default;

 private:
  std::shared_ptr<const io::CoopsCatalog> current_;
};

using DatumSweep = std::variant<FullSweep, CarryForward>;

/// How many slices the stations with a table fall in: a refresh asks one
/// slice's datums.json, a sixth of them (decision 89).
inline constexpr std::uint32_t datum_slices = 6;

/// The station's slice: FNV-1a (32-bit) of its id, modulo datum_slices.
[[nodiscard]] constexpr std::uint32_t datum_slice(
    const core::StationId<core::provider::Coops>& id) noexcept {
  const std::uint32_t hash = std::ranges::fold_left(
      id.value(), std::uint32_t{2'166'136'261U}, [](std::uint32_t h, char c) {
        return (h ^ static_cast<std::uint8_t>(c)) * 16'777'619U;
      });
  return hash % datum_slices;
}

/// The slice a refresh that starts at `generated` asks: its UTC day number
/// d (days since 1970-01-01) by Fibonacci hashing, floor(datum_slices *
/// frac(d * golden ratio)). Deterministic, so every machine asks the same
/// stations on a given day; and, unlike d modulo datum_slices, no interval
/// between refreshes returns to the same slice every time (the 30-day
/// staleness age is a multiple of 6 days). Refreshes a day apart cover
/// every slice within 8, 30 days apart within 11, 31 days apart within 7
/// (measured for refreshes starting in 2022 to 2027).
[[nodiscard]] constexpr std::uint32_t refresh_slice(
    core::Time generated) noexcept {
  const auto day = static_cast<std::uint64_t>(
      std::chrono::floor<std::chrono::days>(generated)
          .time_since_epoch()
          .count());
  const std::uint64_t fraction = (day * 0x9E37'79B9'7F4A'7C15ULL) >> 32U;
  return static_cast<std::uint32_t>((fraction * datum_slices) >> 32U);
}

/// Whether a refresh that starts at `generated` asks the datums.json of a
/// station that has a table: its slice is the refresh's.
[[nodiscard]] constexpr bool refreshes_datums(
    const core::StationId<core::provider::Coops>& id,
    core::Time generated) noexcept {
  return datum_slice(id) == refresh_slice(generated);
}

/// A CO-OPS catalog build: every list, under `header`, then the datums
/// `datums` says.
struct CoopsRequest {
  io::CatalogHeader header;
  DatumSweep datums;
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
/// datums, the lists that gave none (failed, lenient), and the build's
/// header.
struct ListedStations {
  std::vector<CoopsEntry> entries;
  std::vector<io::wire::coops::StationList> lost_lists;
  io::CatalogHeader header;
  friend bool operator==(const ListedStations&,
                         const ListedStations&) = default;
};

/// Stage 1: the four lists (io::wire::coops::every_station_list), one unit
/// each, from the metadata API; a refusal (`{"errorMsg": ...}`) is a
/// ServiceError, and a list of no station ("no data", or empty) is NoData:
/// CO-OPS lists hundreds, so an empty one is lost, not a catalog without
/// its stations.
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
  /// kept); a list that failed (lenient) is left out of the merge and
  /// named in ListedStations::lost_lists.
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
/// fold's identity; by entry, the datums it keeps unless its datums.json
/// answers (a refresh's current ones; none in a full sweep or for a new
/// station); the entries whose datums.json is asked, ascending; and the
/// header.
struct DatumsRequest {
  std::vector<CoopsEntry> entries;
  std::vector<std::optional<io::wire::coops::StationDatums>> kept;
  std::vector<std::uint32_t> asked;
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

/// Stage 2: one datums.json per asked station (fetch::coops::DatumStation,
/// labelled DatumsPart). The value is the catalog: every listed station,
/// each with its datums (io::wire::coops::with_datums) where they came
/// back, else its kept ones (DatumsRequest::kept), else none. So in a full
/// sweep a station whose datums.json failed (lenient) stays without a
/// table, and in a refresh it keeps its current one. The listed stations
/// are the catalog whatever came back: with no station asked, or every
/// datums.json lost, the stage still merges (merges_without_data).
struct CoopsDatumsSpec {
  using Request = DatumsRequest;
  using Unit = DatumsUnit;
  using Target = DatumsTarget;
  using Parsed = DatumsPage;
  using Part = DatumsPage;
  using Value = io::CoopsCatalog;
  static constexpr bool merges_without_data = true;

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

/// The listed stations to stage 2's request: in a full sweep every station
/// is asked; a refresh carries its datums forward (CarryForward).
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
