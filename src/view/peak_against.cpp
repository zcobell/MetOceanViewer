// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/peak_against.hpp"

#include <optional>

#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

namespace mov::view {

std::optional<PeakAgainst> peak_against(
    const ShownSeries& /*series*/, const ShownSeries& /*other*/,
    const std::optional<core::TimeRange>& /*within*/) {
  return std::nullopt;
}

}  // namespace mov::view
