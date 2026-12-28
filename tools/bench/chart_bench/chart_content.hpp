// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/app/chart_content.hpp"
#include "scenario.hpp"

class QTimeZone;

namespace mov::bench {

/// A scenario's series as the application hands them to its chart: those of
/// one gauge in Details, or a station each, with a compare slot's color.
/// Times are in `zone`.
[[nodiscard]] app::ChartContent make_content(const Scenario& scenario,
                                             const QTimeZone& zone);

}  // namespace mov::bench
