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
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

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

/// A plain gauge's depends on what the station offers, its first series when
/// none is named.
template <core::PlainGauge P>
[[nodiscard]] std::expected<core::gauge::Request<P>, core::gauge::NotOffered>
request_for(const io::CatalogEntry<P>& entry, const GaugeFetch<P>& fetch) {
  const core::gauge::OfferedSet& offered = entry.caps.series;
  return core::gauge::Request<P>::make(
      entry.station.id, offered,
      fetch.series.value_or(
          core::gauge::SeriesKeys{offered.view().front().key}),
      fetch.range);
}

/// The run's estimate (fetch::estimated_samples per station, times
/// stations, saturating) against
/// `max_samples`: above it, too_many_samples, which suggests a shorter
/// range, fewer stations or a larger --max-samples.
[[nodiscard]] std::expected<void, UsageError> check_memory(
    std::uint64_t per_station, std::size_t stations, std::uint64_t max_samples);

}  // namespace mov::cli
