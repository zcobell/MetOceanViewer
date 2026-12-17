// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A secret kept in a file only its owner may read (docs/providers-design.md
// §8): the CLI's `--api-key-file` (§9.4), and the app's plain-text fallback
// where no keychain backend exists (decision 35, docs/gui-design.md §4.12).

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#include "mov/io/error.hpp"

namespace mov::io {

/// The largest key file read or written (a key is far shorter).
inline constexpr std::uintmax_t max_key_file_bytes = 4096;

enum class KeyFileErrc : std::uint8_t {
  /// It cannot be opened or read (error: why; a missing file is
  /// std::errc::no_such_file_or_directory).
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
/// newline is usual). What the text must be is the caller's to check
/// (providers::ApiKey::make for the USGS key). The checks are made on the
/// open file (fstat), so the file checked is the file read.
/// Blocking I/O: not on the GUI thread.
[[nodiscard]] std::expected<std::string, KeyFileError> read_key_file(
    const std::filesystem::path& path);

/// Replaces `path` atomically with `text` and a newline, so that only its
/// owner may read or write it: on POSIX the new file is created with mode
/// 0600 (the umask can only clear bits), so the text is never readable by
/// others, not even while it is written, and the file stays 0600 whatever
/// the mode of the file it replaces. On Windows it inherits the ACL of its
/// directory (the app-local data directory is the user's own). The
/// directory must exist. A text that read_key_file could not read back (over
/// max_key_file_bytes with its newline) is FileOp::write with
/// std::errc::file_too_large, and nothing is written. Errors as
/// detail::write_text_atomic (a read-only target is permission_denied).
/// Blocking I/O: not on the GUI thread.
[[nodiscard]] std::expected<void, FileError> write_key_file(
    const std::filesystem::path& path, std::string_view text);

}  // namespace mov::io
