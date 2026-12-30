// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <string_view>

#include "mov/app/refresh_outcome.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

/// The toast a requested refresh of `network` (its name as the Data panel
/// shows it) ends in (docs/gui-design.md §4.5): success when accepted and
/// saved; a warning when accepted but not saved, kept or stalled; an error
/// when the layer could not be built; none after a cancel, which the user
/// made.
[[nodiscard]] std::optional<Toast> refresh_toast(std::string_view network,
                                                 const RefreshOutcome& outcome);

}  // namespace mov::app
