// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What a plain gauge network writes of its fetches, and what all of them
// share. A network gives a Wire (its exchanges, and how each is spelled and
// read) and a Network (the plans of its data and of its catalog).

#pragma once

#include <chrono>
#include <concepts>
#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/spec/catalog_of.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::fetch::gauge {

/// What a network writes of the stage that reads its data: which exchanges a
/// request needs, and how each is spelled and read. A Chunk is one exchange
/// and carries all that its parse needs. What an exchange brings beside what
/// was asked for (another series, rows outside the range) may come back whole:
/// Spec cuts it.
template <class W>
concept Wire =
    requires(const typename W::Request& request, const typename W::Chunk& chunk,
             core::Time now, const UnitOutcome<core::gauge::Answer>& outcome,
             const Body& body, const io::ReadContext& ctx) {
      requires std::equality_comparable<typename W::Chunk>;
      {
        W::chunks(request, now)
      } -> std::same_as<std::expected<std::vector<typename W::Chunk>, Error>>;
      {
        W::next(request, chunk, outcome)
      } -> std::same_as<std::expected<std::vector<typename W::Chunk>, Error>>;
      { W::origin(chunk) } -> std::same_as<Origin>;
      { W::label(chunk) } -> std::same_as<UnitLabel>;
      { W::wire(chunk) } -> std::same_as<WireRequest>;
      {
        W::parse(chunk, body, ctx)
      } -> std::same_as<ParseResult<core::gauge::Answer>>;
      // What the caller asked for: the answer holds no other series, and no
      // row of another time.
      { W::range(request) } -> std::same_as<core::TimeRange>;
      { W::series(request) } -> std::same_as<core::gauge::SeriesKeys>;
    };

/// Whether any series of the answer has a row.
[[nodiscard]] bool has_rows(const core::gauge::Answer& answer) noexcept;

/// The parts of one fetch as its answer: the series of `keys`. A series' rows
/// are joined in plan order, as io::fold joins a column: at equal times the
/// earlier part's row stays, and the other is counted in a warning. They are
/// cut to `range`, and a series without a row in it is left out; an answer
/// without any is NoData. Its zero has the heights that any part knows
/// (core::gauge::Zero::joined). Two heights of one time, and two lengths that
/// the values are means over, are `inconsistent_metadata` (subject: the key):
/// either of them may be the wrong one.
[[nodiscard]] std::expected<io::Read<core::gauge::Answer>, Error> join(
    std::vector<core::gauge::Answer> parts, const core::gauge::SeriesKeys& keys,
    core::TimeRange range, const core::StopToken& stop);

/// The stage that reads a network's data: a WireSpec made of its Wire.
template <Wire W>
struct Spec {
  using Request = typename W::Request;
  using Unit = typename W::Chunk;
  using Target = typename W::Chunk;
  using Parsed = core::gauge::Answer;
  using Part = core::gauge::Answer;
  using Value = core::gauge::Answer;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now) {
    return W::chunks(request, now);
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& target) {
    return W::origin(target);
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return W::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome) {
    return W::next(request, unit, outcome);
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& part) noexcept {
    return has_rows(part);
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop) {
    return join(std::move(parts), W::series(request), W::range(request), stop);
  }
  [[nodiscard]] static WireRequest wire(const Target& target) {
    return W::wire(target);
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx) {
    return W::parse(target, body, ctx);
  }
};

/// The request of a network's catalog. A refresh has the catalog in use, whose
/// facts stay where the service fails to give a station's again.
template <core::PlainGauge P>
struct CatalogRequest {
  io::CatalogHeader header;
  /// nullptr for a build from nothing.
  std::shared_ptr<const io::Catalog<P>> current = nullptr;
  friend bool operator==(const CatalogRequest&,
                         const CatalogRequest&) = default;
};

/// What a network writes of the stage that makes its catalog. A Page is what
/// one exchange gives; the exchanges that a list leads to (one for each
/// station) come from `next`. `max_stations` is the most that the network can
/// have, with room to grow: a list of more is not this network's, and without
/// a bound it could ask for a request each.
template <class W>
concept CatalogWire =
    core::PlainGauge<typename W::Provider> and
    requires(const CatalogRequest<typename W::Provider>& request,
             const typename W::Chunk& chunk,
             const UnitOutcome<typename W::Page>& outcome, const Body& body,
             const io::ReadContext& ctx, std::vector<typename W::Page> pages) {
      requires std::equality_comparable<typename W::Chunk>;
      requires std::same_as<decltype(W::max_stations), const std::size_t>;
      requires W::max_stations > 0;
      { W::chunks() } -> std::same_as<std::vector<typename W::Chunk>>;
      {
        W::next(chunk, outcome)
      } -> std::same_as<std::vector<typename W::Chunk>>;
      { W::origin(chunk) } -> std::same_as<Origin>;
      { W::label(chunk) } -> std::same_as<UnitLabel>;
      { W::wire(chunk) } -> std::same_as<WireRequest>;
      {
        W::parse(chunk, body, ctx)
      } -> std::same_as<ParseResult<typename W::Page>>;
      // The pages that came, in plan order, as the catalog's stations.
      {
        W::entries(request, std::move(pages))
      } -> std::same_as<
          io::Read<std::vector<io::CatalogEntry<typename W::Provider>>>>;
    };

/// The stage that makes a catalog: a WireSpec made of a CatalogWire.
template <CatalogWire W>
struct CatalogSpec {
  using Request = CatalogRequest<typename W::Provider>;
  using Unit = typename W::Chunk;
  using Target = typename W::Chunk;
  using Parsed = typename W::Page;
  using Part = typename W::Page;
  using Value = io::Catalog<typename W::Provider>;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& /*request*/, core::Time /*now*/) {
    return W::chunks();
  }
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return {unit};
  }
  [[nodiscard]] static Origin origin(const Target& target) {
    return W::origin(target);
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) {
    return W::label(unit);
  }
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& /*request*/, const Unit& unit,
      const UnitOutcome<Parsed>& outcome) {
    return bounded(W::next(unit, outcome));
  }
  [[nodiscard]] static Part into_part(Received<Parsed> received) {
    return std::move(received).into_first();
  }
  [[nodiscard]] static bool has_data(const Part& /*part*/) noexcept {
    return true;  // a page without data is Absent, and no part
  }
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop) {
    if (stop.stop_requested()) {
      return std::unexpected{Error{core::Cancelled{}}};
    }
    auto entries = W::entries(request, std::move(parts));
    return bounded(std::move(entries.value)).and_then([&](auto stations) {
      return catalog::catalog_of<typename W::Provider>(
          request.header, {.value = std::move(stations),
                           .warnings = std::move(entries.warnings)});
    });
  }
  [[nodiscard]] static WireRequest wire(const Target& target) {
    return W::wire(target);
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx) {
    return W::parse(target, body, ctx);
  }

 private:
  /// `all`, one for each station, unless the network cannot have that many.
  template <class T>
  [[nodiscard]] static std::expected<std::vector<T>, Error> bounded(
      std::vector<T> all) {
    if (all.size() > W::max_stations) {
      return std::unexpected{
          Error{io::FormatError{.code = io::FormatErrc::too_many_stations,
                                .subject = std::to_string(all.size())}}};
    }
    return all;
  }
};

/// All that providers and the command line need of a network's fetches. Each
/// network specializes it in fetch/plan/<token>.hpp.
template <core::PlainGauge P>
struct Network;

template <class P>
concept Fetched =
    core::PlainGauge<P> and requires(const core::gauge::Request<P>& request,
                                     const core::StationId<P>& station) {
      // OneStage<...> or TwoStages<...>.
      requires std::same_as<typename Network<P>::Plan::Request,
                            core::gauge::Request<P>>;
      requires std::same_as<typename Network<P>::Plan::Value,
                            core::gauge::Answer>;
      requires std::same_as<typename Network<P>::CatalogPlan::Request,
                            CatalogRequest<P>>;
      requires std::same_as<typename Network<P>::CatalogPlan::Value,
                            io::Catalog<P>>;
      // What a build is made from, for the catalog's header.
      {
        Network<P>::catalog_sources()
      } -> std::same_as<std::vector<io::wire::Target>>;
      // The host that a station's data come from, and the finest step that a
      // request's values can have.
      { Network<P>::host(station) } -> std::same_as<Host>;
      { Network<P>::cadence(request) } -> std::same_as<std::chrono::seconds>;
    };

}  // namespace mov::fetch::gauge
