// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/data_state.hpp"

#include <optional>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/core/time.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

SeriesSource source_of(const Arrival& arrival) {
  return std::visit([](const auto& a) { return SeriesSource{a.raw}; }, arrival);
}

view::StationRef station_of(const Arrival& arrival) {
  return std::visit([](const auto& a) { return view::StationRef{a.station}; },
                    arrival);
}

std::optional<core::TimeRange> requested_of(const Arrival& arrival) {
  const auto* const fetched = std::get_if<FetchedArrival>(&arrival);
  return fetched != nullptr ? std::optional{fetched->requested} : std::nullopt;
}

}  // namespace mov::app
