// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS API key of `--api-key-file` (docs/providers-design.md section
// 9.4): read from a file the user keeps private, never from the command
// line, where every user of the machine could read it.

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <system_error>

namespace mov::cli {

/// The largest key file read (a key is far shorter).
inline constexpr std::uintmax_t max_key_file_bytes = 4096;

enum class KeyFileErrc : std::uint8_t {
  /// It cannot be opened or read (error: why).
  cannot_read,
  /// Not a regular file (a directory, a FIFO, a device).
  not_regular,
  /// More than max_key_file_bytes.
  too_large,
  /// POSIX: its group or other users may read it (chmod 600 fixes it).
  readable_by_others,
};

struct KeyFileError {
  KeyFileErrc code;
  std::error_code error{};
  friend bool operator==(const KeyFileError&, const KeyFileError&) = default;
};

/// The file's text with the white space around it trimmed (a trailing
/// newline is usual). The key itself is checked by providers::ApiKey::make.
/// Blocking I/O, once, before the run starts.
[[nodiscard]] std::expected<std::string, KeyFileError> read_key_file(
    const std::filesystem::path& path);

}  // namespace mov::cli
