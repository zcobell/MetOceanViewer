// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::fetch::kartverket {

using core::provider::Kartverket;

/// The data: a window of at most a year after the other, each with the series
/// that are asked for. What is measured is not asked for after `now`.
struct DataWire {
  using Request = core::gauge::Request<Kartverket>;
  struct Chunk {
    core::StationId<Kartverket> station;
    io::wire::kartverket::Values values;
    io::wire::kartverket::DataWindow window;
    friend bool operator==(const Chunk&, const Chunk&) = default;
  };

  /// UnsupportedRange for years that the service cannot be asked for, and
  /// UnknownSeries for a key that is not one of Kartverket's two.
  [[nodiscard]] static std::expected<std::vector<Chunk>, Error> chunks(
      const Request& request, core::Time now);
  [[nodiscard]] static std::expected<std::vector<Chunk>, Error> next(
      const Request& /*request*/, const Chunk& /*chunk*/,
      const UnitOutcome<core::gauge::Answer>& /*outcome*/) {
    return std::vector<Chunk>{};
  }
  [[nodiscard]] static Origin origin(const Chunk& /*chunk*/) noexcept {
    return Origin::kartverket;
  }
  [[nodiscard]] static UnitLabel label(const Chunk& chunk) noexcept {
    return Window{.range = chunk.window.range()};
  }
  [[nodiscard]] static WireRequest wire(const Chunk& chunk) {
    return WireRequest{.target = io::wire::kartverket::data_target(
                           chunk.station, chunk.values, chunk.window)};
  }
  [[nodiscard]] static ParseResult<core::gauge::Answer> parse(
      const Chunk& chunk, const Body& body, const io::ReadContext& ctx);
  [[nodiscard]] static core::TimeRange range(const Request& request) noexcept {
    return request.range();
  }
  [[nodiscard]] static core::gauge::SeriesKeys series(const Request& request) {
    return request.series();
  }
};

/// The catalog: the list of permanent gauges, then the levels of each. A gauge
/// whose levels fail keeps the heights it had, or has none.
struct CatalogWire {
  using Provider = Kartverket;
  /// Kartverket lists 33.
  static constexpr std::size_t max_stations = 1'000;
  struct List {
    friend constexpr bool operator==(List, List) = default;
  };
  struct LevelsOf {
    core::StationId<Kartverket> station;
    /// Its place in the list.
    std::size_t index;
    friend bool operator==(const LevelsOf&, const LevelsOf&) = default;
  };
  using Chunk = std::variant<List, LevelsOf>;

  using Gauges = std::vector<core::GaugeStation<Kartverket>>;
  struct Heights {
    core::StationId<Kartverket> station;
    core::DatumTable table;
  };
  using Page = std::variant<Gauges, Heights>;

  [[nodiscard]] static std::vector<Chunk> chunks() { return {List{}}; }
  [[nodiscard]] static std::vector<Chunk> next(
      const Chunk& chunk, const UnitOutcome<Page>& outcome);
  [[nodiscard]] static Origin origin(const Chunk& /*chunk*/) noexcept {
    return Origin::kartverket;
  }
  [[nodiscard]] static UnitLabel label(const Chunk& chunk);
  [[nodiscard]] static WireRequest wire(const Chunk& chunk);
  /// A list without a gauge is NoData, and no catalog.
  [[nodiscard]] static ParseResult<Page> parse(const Chunk& chunk,
                                               const Body& body,
                                               const io::ReadContext& ctx);
  [[nodiscard]] static io::Read<std::vector<io::CatalogEntry<Kartverket>>>
  entries(const gauge::CatalogRequest<Kartverket>& request,
          std::vector<Page> pages);
};

}  // namespace mov::fetch::kartverket

namespace mov::fetch::gauge {

template <>
struct Network<core::provider::Kartverket> {
  using Plan = OneStage<Spec<kartverket::DataWire>>;
  using CatalogPlan = OneStage<CatalogSpec<kartverket::CatalogWire>>;

  [[nodiscard]] static std::vector<io::wire::Target> catalog_sources() {
    return {io::wire::kartverket::station_list_target()};
  }
  [[nodiscard]] static Host host(
      const core::StationId<core::provider::Kartverket>& /*station*/) noexcept {
    return host_of(Origin::kartverket);
  }
  [[nodiscard]] static std::chrono::seconds cadence(
      const core::gauge::Request<
          core::provider::Kartverket>& /*request*/) noexcept {
    return io::wire::kartverket::cadence;
  }
};
static_assert(Fetched<core::provider::Kartverket>);

}  // namespace mov::fetch::gauge
