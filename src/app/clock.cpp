// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/clock.hpp"

#include <optional>
#include <utility>

#include "mov/core/time.hpp"
#include "mov/providers/forward_clock.hpp"

namespace mov::app {

SteadyWallClock::SteadyWallClock(std::optional<core::Time> start,
                                 providers::ClockSources sources)
    : clock_{start, std::move(sources)} {}

core::Time SteadyWallClock::now() const { return clock_.now(); }

}  // namespace mov::app
