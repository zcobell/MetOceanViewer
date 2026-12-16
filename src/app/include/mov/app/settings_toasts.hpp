// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The toasts about the settings file (docs/gui-design.md §4.10): what the
// startup read found, and a background write that did not land. Neither
// has an origin: no source answers or withdraws them.

#include <optional>

#include "mov/app/settings_file.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

/// The warning about the startup read: an unreadable file, else the values
/// the app rejected for their defaults; none when the report is clean.
[[nodiscard]] std::optional<Toast> settings_report_toast(
    const SettingsReport& report);

/// The error about a settings write that did not land.
[[nodiscard]] Toast settings_write_toast(const SettingsWriteError& error);

}  // namespace mov::app
