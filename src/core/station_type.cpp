// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/provider/station_type.hpp"

#include <algorithm>
#include <chrono>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/usgs.hpp"

namespace mov::core {

bool usgs_site_current(const Capabilities<provider::Usgs>& caps,
                       std::chrono::sys_days generated) noexcept {
  const std::chrono::sys_days oldest = generated - usgs_current_within;
  return std::ranges::any_of(caps.series.items(),
                             [oldest](const usgs::SeriesInfo& s) {
                               const auto last = s.validity.last();
                               return not last or *last >= oldest;
                             });
}

}  // namespace mov::core
