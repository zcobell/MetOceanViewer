// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a request takes, known before any exchange: the samples that it can
// deliver, for a bound on memory checked before the network, and how much is
// asked of the service.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ranges>
#include <utility>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/policy.hpp"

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

/// A number of requests for each of every_host, in its order.
using RequestsByHost = std::array<std::size_t, every_host.size()>;
[[nodiscard]] constexpr std::size_t& requests_to(RequestsByHost& all,
                                                 Host host) noexcept {
  return all[static_cast<std::size_t>(std::to_underlying(host))];
}
[[nodiscard]] constexpr std::size_t requests_in(
    const RequestsByHost& all) noexcept {
  return std::ranges::fold_left(all, std::size_t{0}, std::plus{});
}

/// What a server takes for an answer, where that decides and not the time that
/// is left between two requests. Assumed, and not measured.
inline constexpr std::chrono::milliseconds assumed_answer_time{400};
/// How long `requests` take, roughly: the hosts are asked at the same time,
/// each as its policy for `key` allows, and nobody else asks them.
[[nodiscard]] constexpr std::chrono::milliseconds rough_duration(
    const RequestsByHost& requests, KeyPresence key) noexcept {
  return std::ranges::max(
      every_host | std::views::transform([&](Host host) {
        const HostPolicy limits = policy(host, key);
        const auto count = static_cast<std::chrono::milliseconds::rep>(
            requests[static_cast<std::size_t>(std::to_underlying(host))]);
        return count * std::max(limits.min_spacing,
                                assumed_answer_time / limits.max_in_flight);
      }));
}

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
