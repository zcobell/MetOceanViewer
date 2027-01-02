// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <catch2/catch_message.hpp>
#include <chrono>
#include <ranges>
#include <string>
#include <utility>

#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"

// The plain gauge networks that are built, for the test that each layer has of
// them: it calls what the layer's shared code needs of a network. The files of
// a network are found by their names, so one with a wrong name is not in the
// build; then such a test does not link, or fails with the network's name.
namespace mov::test {

/// Calls `f.template operator()<P>()` for each network, its token in the
/// messages of what fails.
template <class F>
void for_each_built_gauge(F f) {
  core::for_each_type(core::Networks{}, [&f]<class P>() {
    if constexpr (core::PlainGauge<P>) {
      INFO("network " << core::to_token(P::source));
      f.template operator()<P>();
    }
  });
}

/// A few stations of P as its catalog has them:
/// tests/fixtures/io/station_catalog/<token>.json, which every network has.
template <core::PlainGauge P>
[[nodiscard]] io::Catalog<P> gauge_catalog() {
  const core::Time long_after{std::chrono::sys_days{std::chrono::year{2100} /
                                                    std::chrono::January / 1}};
  return must(io::read_station_catalog(
                  fixture("io/station_catalog/" +
                          std::string{core::to_token(P::source)} + ".json"),
                  long_after, {})
                  .and_then([](io::Read<io::StationCatalog> read) {
                    return io::catalog_of<P>(std::move(read));
                  }))
      .value;
}

/// The request for every series of the catalog's first station, over a day.
template <core::PlainGauge P>
[[nodiscard]] core::gauge::Request<P> request_to_first(
    const io::Catalog<P>& catalog, core::TimeRange range) {
  const io::CatalogEntry<P>& entry = catalog.entries().front();
  const core::gauge::OfferedSet& offered = entry.caps.series;
  return must(core::gauge::Request<P>::make(
      entry.station.id, offered,
      must(core::gauge::SeriesKeys::make(core::to_vector(
          offered.view() |
          std::views::transform(&core::gauge::OfferedSeries::key)))),
      range));
}

}  // namespace mov::test
