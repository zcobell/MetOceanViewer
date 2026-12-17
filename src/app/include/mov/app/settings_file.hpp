// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The settings file (docs/gui-design.md §4.10): an IniFormat file that
// QSettings reads and writes; the values in it are view's
// (parse_user_settings, serialize_user_settings). It is read once,
// synchronously, as AppServices is made in main() (decision 87, the one
// blocking read the app does), and written by the SettingsWriter on its
// queue.

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <variant>
#include <vector>

#include "mov/fetch/thrown.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// What QSettings::status() reported.
enum class SettingsFileFault : std::uint8_t {
  access,  ///< the file or its directory cannot be read or written
  format,  ///< the file is not an INI file QSettings can read
};

/// The settings file was there but could not be read: every key took its
/// default.
struct SettingsReadError {
  SettingsFileFault fault;
  std::filesystem::path file;
  friend bool operator==(const SettingsReadError&,
                         const SettingsReadError&) = default;
};

/// A write of the settings that did not land.
struct SettingsWriteError {
  /// QSettings' verdict, or what the write threw.
  std::variant<SettingsFileFault, fetch::Thrown> cause;
  std::filesystem::path file;
  friend bool operator==(const SettingsWriteError&,
                         const SettingsWriteError&) = default;
};

/// What the startup read found wrong, told once in a toast after startup
/// (settings_report_toast). Either makes the file one to rewrite at quit,
/// so the toast is not shown again.
struct SettingsReport {
  /// Set when the file could not be read at all. A missing file is not an
  /// error: it is a first run.
  std::optional<SettingsReadError> error;
  /// Values the file has that were rejected for their defaults.
  std::vector<view::SettingProblem> rejected;

  /// Nothing to tell: the file holds exactly the settings read from it.
  [[nodiscard]] bool clean() const noexcept {
    return not error and rejected.empty();
  }
};

/// What reading the file at startup gave.
struct SettingsRead {
  /// The settings, each key's default where the file has no usable value.
  view::UserSettings settings;
  SettingsReport report;
};

/// Reads `file` (IniFormat). Blocking: main() only (decision 87).
[[nodiscard]] SettingsRead read_settings_file(
    const std::filesystem::path& file);

/// Writes each of `entries` into `file` and syncs it. Keys it does not name
/// stay as they are (a newer version's, say). Blocking: the settings
/// queue's thread only.
[[nodiscard]] std::expected<void, SettingsWriteError> write_settings_file(
    const std::filesystem::path& file, const view::SettingsEntries& entries);

}  // namespace mov::app
