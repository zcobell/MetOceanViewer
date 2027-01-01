// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a request takes, known before any exchange: the samples that it can
// deliver, for a bound on memory checked before the network, and how much is
// asked of the service.

#include <cstddef>
#include <cstdint>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"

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

/// The requests that a fetch of `request` made at `now` starts with: one for
/// each window or file of its range. More can follow, of a further page or in
/// place of a file that is not there. 0 for a request that sends nothing.
[[nodiscard]] std::size_t first_requests(const core::ProviderRequest& request,
                                         core::Time now);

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
