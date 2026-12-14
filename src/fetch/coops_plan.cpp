// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <cstdint>
#include <expected>
#include <ranges>
#include <tuple>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/coops.hpp"

namespace mov::fetch::coops {

std::expected<std::vector<Unit>, Error> initial(
    const core::coops::Request& request) {
  const auto cut = windows(request);
  if (not cut) {
    return std::unexpected{Error{cut.error()}};
  }
  return core::to_vector(*cut |
                         std::views::transform([](core::TimeRange window) {
                           return Unit{.window = window};
                         }));
}

std::vector<DatumStation> initial(const DatumStations& request) {
  const auto count = static_cast<std::uint32_t>(request.stations.size());
  return core::to_vector(
      std::views::zip(std::views::iota(std::uint32_t{0}, count),
                      request.stations) |
      std::views::transform([](const auto& numbered) {
        const auto& [index, station] = numbered;
        return DatumStation{.index = index, .station = station};
      }));
}

}  // namespace mov::fetch::coops
