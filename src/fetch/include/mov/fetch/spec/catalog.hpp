// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The station catalog builds (docs/providers-design.md §5.2, §6.7, §7): the
// stages that fetch a provider's station list and turn it into catalog
// entries. Run leniently in the background by the app's refresh, and by the
// CLI's `stations build`. The catalog's header (when, from where) is the
// caller's: a stage has no clock.

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/plan/usgs.hpp"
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

// ---- CO-OPS: the station lists, then each station's datums ----------------

/// A CO-OPS catalog build (no parameters: every list).
struct CoopsRequest {
  friend constexpr bool operator==(CoopsRequest, CoopsRequest) = default;
};

/// One station list.
struct ListUnit {
  io::wire::coops::StationList list;
  friend constexpr bool operator==(ListUnit, ListUnit) = default;
};

struct ListTarget {
  io::wire::Composed request;
  io::wire::coops::StationList list;
  friend bool operator==(const ListTarget&, const ListTarget&) = default;
};

/// A list read: station records, or the tide-prediction list's types.
struct ListPage {
  io::wire::coops::StationList list;
  std::variant<std::vector<io::wire::coops::StationRecord>,
               std::vector<io::wire::coops::PredictionStation>>
      records;
  friend bool operator==(const ListPage&, const ListPage&) = default;
};

/// The stations the lists give, merged (merge_station_lists), before their
/// datums.
struct ListedStations {
  std::vector<CoopsEntry> entries;
  friend bool operator==(const ListedStations&,
                         const ListedStations&) = default;
};

/// Stage 1: the four lists (io::wire::coops::every_station_list), one unit
/// each, from the metadata API; a refusal (`{"errorMsg": ...}`) is a
/// ServiceError.
struct CoopsListsSpec {
  using Request = CoopsRequest;
  using Unit = ListUnit;
  using Target = ListTarget;
  using Parsed = ListPage;
  using Part = ListPage;
  using Value = ListedStations;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_metadata;
  }
  [[nodiscard]] static UnitLabel label(const Request& request,
                                       const Unit& unit) noexcept;
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept;
  /// The lists merged (io::wire::coops::merge_station_lists, its warnings
  /// kept); a list that failed (lenient) is left out of the merge.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};

/// The listed stations, shared read-only by every datums unit, so the
/// stage's merge (which sees only parts) keeps a station whose datums.json
/// failed: without a table (§7, N S7).
using SharedEntries = std::shared_ptr<const std::vector<CoopsEntry>>;

/// Stage 2's request, made only by CoopsBind.
struct DatumsRequest {
  SharedEntries entries;
  friend bool operator==(const DatumsRequest& a, const DatumsRequest& b) {
    return *a.entries == *b.entries;
  }
};

struct DatumsTarget {
  io::wire::Composed request;
  std::uint32_t index;
  SharedEntries entries;
  friend bool operator==(const DatumsTarget&, const DatumsTarget&) = default;
};

/// One station's datums.json, read; with the stations it belongs among.
struct DatumsPage {
  std::uint32_t index;
  io::wire::coops::StationDatums datums;
  SharedEntries entries;
  friend bool operator==(const DatumsPage&, const DatumsPage&) = default;
};

/// Stage 2: one datums.json per station (fetch::coops::DatumsUnit). The
/// value is every listed station, each with its datums where they came
/// back (io::wire::coops::with_datums), in the listed order.
struct CoopsDatumsSpec {
  using Request = DatumsRequest;
  using Unit = coops::DatumsUnit;
  using Target = DatumsTarget;
  using Parsed = DatumsPage;
  using Part = DatumsPage;
  using Value = std::vector<CoopsEntry>;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_metadata;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return coops::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& /*part*/) noexcept {
    return true;  // a station's datums (a table or none) are its data
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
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
  friend constexpr bool operator==(UsgsRequest, UsgsRequest) = default;
};

/// A page of the catalog (a chain of `next` links).
struct UsgsUnit {
  usgs::PageUnit<io::wire::Verbatim, NoPosition> page;
  friend bool operator==(const UsgsUnit&, const UsgsUnit&) = default;
};

struct UsgsTarget {
  io::wire::Target request;
  friend bool operator==(const UsgsTarget&, const UsgsTarget&) = default;
};

/// The pages a catalog may take (one held all 29,017 rows on 2026-10-15).
inline constexpr std::uint32_t max_usgs_catalog_pages = 16;

/// The rows of every page, grouped into sites: a site's name and position
/// are its first row's, its validity unknown (the catalog's series carry
/// theirs), its capabilities the SeriesSet of its rows. A site whose rows
/// repeat a series id is left out (`station_skipped`, subject
/// `duplicate_series`, counted).
struct UsgsCatalogSpec {
  using Request = UsgsRequest;
  using Unit = UsgsUnit;
  using Target = UsgsTarget;
  using Parsed = io::wire::usgs::CatalogPage;
  using Part = std::vector<io::wire::usgs::SiteSeries>;
  using Value = std::vector<UsgsEntry>;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::usgs;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return CatalogPart{.index = unit.page.guard.taken() - 1};
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};

/// The sites of the catalog rows (UsgsCatalogSpec's merge), by id.
[[nodiscard]] io::Read<std::vector<UsgsEntry>> group_sites(
    std::vector<io::wire::usgs::SiteSeries> rows);

// ---- NDBC: the active station list ----------------------------------------

struct NdbcRequest {
  friend constexpr bool operator==(NdbcRequest, NdbcRequest) = default;
};

struct NdbcUnit {
  friend constexpr bool operator==(NdbcUnit, NdbcUnit) = default;
};

struct NdbcTarget {
  io::wire::Composed request;
  friend bool operator==(const NdbcTarget&, const NdbcTarget&) = default;
};

/// Whether a listed station joins the catalog: every station but those
/// that list only a DART feed (`dart="y"` with `met="n"`), which NDBC
/// serves water-column heights only, never standard met (§4.10). The `met`
/// flag alone is not a filter: 41002 and 42040 say `met="n"` and serve
/// standard met files.
[[nodiscard]] bool serves_standard_met(
    const io::wire::ndbc::StationRecord& record) noexcept;

/// activestations.xml, one exchange; the stations that serve_standard_met,
/// the others counted (`station_skipped`, subject `dart_only`).
struct NdbcCatalogSpec {
  using Request = NdbcRequest;
  using Unit = NdbcUnit;
  using Target = NdbcTarget;
  using Parsed = std::vector<io::wire::ndbc::StationRecord>;
  using Part = std::vector<io::wire::ndbc::StationRecord>;
  using Value = std::vector<NdbcEntry>;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& /*request*/, core::Time /*now*/) {
    return std::vector<Unit>{NdbcUnit{}};
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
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
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};

static_assert(WireSpec<CoopsListsSpec> and WireSpec<CoopsDatumsSpec> and
              WireSpec<UsgsCatalogSpec> and WireSpec<NdbcCatalogSpec>);

}  // namespace mov::fetch::catalog
