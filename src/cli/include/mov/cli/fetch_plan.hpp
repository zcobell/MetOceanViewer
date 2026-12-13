// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A fetch command as per-station requests, and the memory bound checked
// before any network (docs/providers-design.md section 9.2, N S12). Pure.

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>

#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"

namespace mov::cli {

/// The request of one station.
[[nodiscard]] core::coops::Request request_for(
    const core::StationId<core::provider::Coops>& station,
    const CoopsFetch& fetch);
[[nodiscard]] core::usgs::Request request_for(
    const core::StationId<core::provider::Usgs>& station,
    const UsgsFetch& fetch);
[[nodiscard]] core::ndbc::StdMet request_for(
    const core::StationId<core::provider::Ndbc>& station,
    const NdbcFetch& fetch);

/// An upper estimate of the samples one station's fetch holds: the range
/// over the finest cadence the request can deliver, times the columns it
/// fetches. CO-OPS: the product's interval (a pair two columns, wind three);
/// USGS instantaneous values one a minute (the finest USGS serves), daily
/// values one a day; NDBC one row every 10 minutes of its 14 columns.
[[nodiscard]] std::uint64_t estimated_samples(const CoopsFetch& fetch);
[[nodiscard]] std::uint64_t estimated_samples(const UsgsFetch& fetch);
[[nodiscard]] std::uint64_t estimated_samples(const NdbcFetch& fetch);

/// The run's estimate (per station times stations, saturating) against
/// `max_samples`: above it, too_many_samples, which suggests a shorter
/// range, fewer stations or a larger --max-samples.
[[nodiscard]] std::expected<void, UsageError> check_memory(
    std::uint64_t per_station, std::size_t stations, std::uint64_t max_samples);

}  // namespace mov::cli
