// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"

namespace mov::test {

/// A station that offers `keys`, whatever its network has: each a flow, which
/// needs no zero.
[[nodiscard]] inline core::gauge::OfferedSet offer_of(
    const std::vector<core::gauge::SeriesKey>& keys) {
  return must(core::gauge::OfferedSet::make(core::to_vector(
      keys | std::views::transform([](const core::gauge::SeriesKey& key) {
        return core::gauge::OfferedSeries{
            .key = key,
            .label = {},
            .quantity = core::Quantity::discharge,
            .unit = core::Unit{core::DischargeUnit::cubic_meter_per_second},
            .role = core::gauge::Role::observed,
            .predicted_by = {},
            .zero = {},
            .days = {}};
      }))));
}

/// The request for `keys` of `station`, as if it offered them.
template <core::PlainGauge P>
[[nodiscard]] core::gauge::Request<P> gauge_request(
    std::string_view station, std::vector<core::gauge::SeriesKey> keys,
    core::TimeRange range) {
  const core::gauge::OfferedSet offer = offer_of(keys);
  return must(core::gauge::Request<P>::make(
      must(core::StationId<P>::make(std::string{station})), offer,
      must(core::gauge::SeriesKeys::make(std::move(keys))), range));
}

}  // namespace mov::test
