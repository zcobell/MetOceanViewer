// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The USGS stages (docs/providers-design.md §5.2, §6.1, §6.6): stage 1 reads
// a site's series rows (resolution, and the series picker's site metadata),
// stage 2 the values of the resolved epochs, continuous or daily, a window
// and a page at a time; Resolve binds them (Then). Next links are io's
// Verbatim, followed under fetch's PageGuard and the OffsetEcho rule of
// §4.9.

#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/paging.hpp"
#include "mov/fetch/plan/usgs.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/usgs.hpp"

namespace mov::fetch::usgs {

/// The link type of every USGS chain.
using Link = io::wire::Verbatim;

static_assert(page_rows == io::wire::usgs::page_rows,
              "fetch plans the pages io asks for (§4.9, For P7)");

/// The link a chain follows after a page (§4.9): a `cursor` link always; an
/// OffsetEcho only from the chain's first page (where it reads the rest of
/// an offset-paged result), never from a later one (where it re-reads the
/// window: a cycle), which ends the chain.
[[nodiscard]] std::optional<Link> link_to_follow(
    const io::wire::usgs::NextPage& next, bool first_page);

/// The PageSummary of a page's paging: its features as the rows (a page of
/// skipped rows is not empty), the link to follow, the extent given.
template <class Position>
[[nodiscard]] PageSummary<Link, Position> summary_of(
    const io::wire::usgs::Paging& paging, std::uint32_t page_number,
    std::optional<Extent<Position>> extent) {
  return PageSummary<Link, Position>{
      .rows = paging.features,
      .extent = std::move(extent),
      .next = link_to_follow(paging.next, page_number == 1)};
}

// ---- stage 1: a site's series --------------------------------------------

/// A page of a site's series rows: the composed first request, or a link.
struct SeriesTarget {
  io::wire::Target request;
  friend bool operator==(const SeriesTarget&, const SeriesTarget&) = default;
};

/// The first page's request: resolution of a continuous or daily request
/// (resolve_target), or every series of a site (site_series_target, the
/// picker's site metadata, §6.6).
[[nodiscard]] io::wire::Composed first_series_target(
    const core::usgs::Continuous& request);
[[nodiscard]] io::wire::Composed first_series_target(
    const core::usgs::Daily& request);
[[nodiscard]] io::wire::Composed first_series_target(
    const core::StationId<core::provider::Usgs>& station);

/// A body of combined-metadata rows (read_series), classified first.
[[nodiscard]] ParseResult<io::wire::usgs::SeriesPage> parse_series_page(
    const SeriesTarget& target, Body body, const io::ReadContext& ctx);

/// The rows of a site's series (combined-metadata), every page of them.
/// Request: a continuous or daily request (stage 1 of a fetch), or a
/// station (the series picker).
template <class R>
struct SeriesSpec {
  using Request = R;
  using Unit = ResolutionUnit<Link>;
  using Target = SeriesTarget;
  using Parsed = io::wire::usgs::SeriesPage;
  using Part = std::vector<core::usgs::SeriesInfo>;
  using Value = std::vector<core::usgs::SeriesInfo>;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& /*request*/, core::Time /*now*/) {
    return std::vector<Unit>{first_resolution_page<Link>()};
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit) {
    if (unit.page.link) {
      return {Target{.request = *unit.page.link}};
    }
    return {Target{.request = first_series_target(request)}};
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::usgs;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return usgs::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& unit,
      const UnitOutcome<Parsed>& outcome) {
    const auto* received = std::get_if<Received<Parsed>>(&outcome);
    if (received == nullptr) {
      return std::vector<Unit>{};
    }
    const auto& page = std::get<Parsed>(received->slots.front());
    return usgs::next(
        unit, summary_of<NoPosition>(page.paging, unit.page.guard.taken(), {}));
  }
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots) {
    Part rows;
    for (auto& slot : slots) {
      if (auto* page = std::get_if<Parsed>(&slot)) {
        rows.insert(rows.end(), std::make_move_iterator(page->series.begin()),
                    std::make_move_iterator(page->series.end()));
      }
    }
    return rows;
  }
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts) {
    Value rows;
    for (auto& part : parts) {
      rows.insert(rows.end(), std::make_move_iterator(part.begin()),
                  std::make_move_iterator(part.end()));
    }
    return io::Read<Value>{.value = std::move(rows), .warnings = {}};
  }

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx) {
    return parse_series_page(target, body, ctx);
  }
};

/// The bind between the stages: the rows to the data request
/// (usgs::bind; its failures are labelled Resolution{0}).
struct Resolve {
  [[nodiscard]] static std::expected<DataRequest<core::usgs::Continuous>,
                                     Failure>
  bind(const core::usgs::Continuous& request,
       std::vector<core::usgs::SeriesInfo>&& rows) {
    return usgs::bind(request, rows);
  }
  [[nodiscard]] static std::expected<DataRequest<core::usgs::Daily>, Failure>
  bind(const core::usgs::Daily& request,
       std::vector<core::usgs::SeriesInfo>&& rows) {
    return usgs::bind(request, rows);
  }
};

// ---- stage 2: values -----------------------------------------------------

/// A page of one epoch's instantaneous values, and the epoch its body
/// belongs to (the series' metadata).
struct ContinuousTarget {
  io::wire::Target request;
  core::usgs::Epoch<core::usgs::Continuous> epoch;
  friend bool operator==(const ContinuousTarget&,
                         const ContinuousTarget&) = default;
};

/// Instantaneous values: one unit per (epoch, window) and page (§5.2),
/// folded in plan order into one TimeSeries; a page whose rows leave its
/// window fails the unit (PagingError outside_window).
struct ContinuousSpec {
  using Request = DataRequest<core::usgs::Continuous>;
  using Unit = ContinuousUnit<Link>;
  using Target = ContinuousTarget;
  using Parsed = io::wire::usgs::ContinuousPage;
  using Part = io::Part;
  using Value = core::TimeSeries;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::usgs;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return usgs::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept;
  /// The parts folded (io::fold: the later-begun epoch's rows win where
  /// epochs overlap, decision 37) into the one series.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};

/// A page of one epoch's daily values.
struct DailyTarget {
  io::wire::Target request;
  core::usgs::Epoch<core::usgs::Daily> epoch;
  friend bool operator==(const DailyTarget&, const DailyTarget&) = default;
};

/// Daily values: one unit per epoch and page, merged by day (the pages come
/// in no time order, §4.9).
struct DailySpec {
  using Request = DataRequest<core::usgs::Daily>;
  using Unit = DailyUnit<Link>;
  using Target = DailyTarget;
  using Parsed = io::wire::usgs::DailyPage;
  using Part = core::DailySeries;
  using Value = core::DailySeries;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::usgs;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return usgs::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return not part.empty();
  }
  /// merge_daily.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};

/// Daily series folded in plan order, the left-biased union by day (an
/// earlier part's day wins; dropped days are one duplicate_times_dropped,
/// subject `usgs:daily`). The first part's metadata and statistic are kept;
/// a later part must agree on quantity, label and datum (MetaMismatch) and
/// have the same unit or one that converts (core::conversion; a value that
/// becomes non-finite is Missing), else UnitMismatch. No parts: an empty
/// series cannot be made, so NoData.
[[nodiscard]] std::expected<io::Read<core::DailySeries>, Error> merge_daily(
    std::vector<core::DailySeries> parts);

static_assert(WireSpec<SeriesSpec<core::usgs::Continuous>> and
              WireSpec<SeriesSpec<core::usgs::Daily>> and
              WireSpec<SeriesSpec<core::StationId<core::provider::Usgs>>> and
              WireSpec<ContinuousSpec> and WireSpec<DailySpec>);

}  // namespace mov::fetch::usgs
