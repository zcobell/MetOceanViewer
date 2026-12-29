// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The shipped station snapshots as the gauges that runs are paired with.

#include <memory>
#include <tuple>
#include <utility>
#include <variant>

#include "mov/io/station_catalog.hpp"
#include "mov/view/pairing.hpp"
#include "snapshot_layers.hpp"

namespace mov::test::view {

[[nodiscard]] inline mov::view::Gauges snapshot_gauges() {
  mov::view::Gauges gauges;
  for (const char* const network : {"noaa_coops", "usgs", "ndbc"}) {
    std::visit(
        [&gauges]<class P>(io::Catalog<P> catalog) {
          std::get<mov::view::SharedGauges<P>>(gauges) =
              std::make_shared<const mov::view::NetworkGauges<P>>(
                  std::make_shared<const io::Catalog<P>>(std::move(catalog)));
        },
        snapshot(network));
  }
  return gauges;
}

}  // namespace mov::test::view
