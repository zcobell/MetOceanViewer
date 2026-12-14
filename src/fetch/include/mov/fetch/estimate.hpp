// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How many samples a request can deliver, known before any exchange: for a
// bound on memory checked before the network (docs/providers-design.md
// section 9.2).

#include <cstdint>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"

namespace mov::fetch {

/// An upper estimate of the samples one station's fetch holds: the range
/// over the finest cadence the request can deliver (a partial last step
/// counts), times the columns it fetches, saturating. CO-OPS: the product's
/// cadence (core::coops::cadence; a pair two columns, wind three); USGS
/// instantaneous values one a minute (the finest USGS serves), daily values
/// one a day; NDBC one row every 10 minutes of its 14 standard-met columns.
[[nodiscard]] std::uint64_t estimated_samples(
    const core::coops::Request& request) noexcept;
[[nodiscard]] std::uint64_t estimated_samples(
    const core::usgs::Request& request) noexcept;
[[nodiscard]] std::uint64_t estimated_samples(
    const core::ndbc::StdMet& request) noexcept;

/// a * b, or the largest uint64 when that overflows.
[[nodiscard]] constexpr std::uint64_t saturating_multiply(
    std::uint64_t a, std::uint64_t b) noexcept {
  constexpr std::uint64_t most = ~std::uint64_t{0};
  if (a != 0 and b > most / a) {
    return most;
  }
  return a * b;
}

}  // namespace mov::fetch
