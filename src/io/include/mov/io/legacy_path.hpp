// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The paths in a v4 session (`.mvs`, docs/legacy-formats.md section 10): what
// a stored text names, seen from the folder the session is in. Values only:
// nothing here looks at the file system, so nothing here can make Windows send
// a login to a server that a stranger's session names.

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <variant>

namespace mov::io {

/// Whose rules a path is read by. A parameter, so that the rules of both are
/// tested on either.
enum class PathStyle : std::uint8_t { posix, windows };

#if defined(_WIN32)
inline constexpr PathStyle native_path_style = PathStyle::windows;
#else
inline constexpr PathStyle native_path_style = PathStyle::posix;
#endif

/// The longest text a v4 session may hold, in bytes: a path, a name, a label.
inline constexpr std::size_t max_legacy_text_bytes = std::size_t{64} * 1024;

/// A file that may be looked for without asking: on this computer, or on the
/// server the session itself was opened from.
struct OpenableFile {
  std::filesystem::path path;
  friend bool operator==(const OpenableFile&, const OpenableFile&) = default;
};

/// A file on a server the session was not opened from. Never open it, nor ask
/// whether it exists, before the user has said so: on Windows that alone can
/// send the login's hash to the server.
struct NetworkFile {
  std::filesystem::path path;
  std::string server;
  friend bool operator==(const NetworkFile&, const NetworkFile&) = default;
};

/// A path that names no file on this computer: a drive letter on macOS or
/// Linux; on Windows a path without its drive or a device (`CON`, `NUL.nc`); or
/// a relative one in a session whose folder has no root that is known. Only
/// its file name is of use.
struct ForeignFile {
  friend bool operator==(const ForeignFile&, const ForeignFile&) = default;
};

using LegacyLocation = std::variant<OpenableFile, NetworkFile, ForeignFile>;

/// A file a v4 session names.
struct LegacyPath {
  /// The text as the session has it: what to show.
  std::string stored;
  /// Its last part: what to look for in a folder the user names. A single
  /// name, never empty, `.` or `..`, so joining it to a folder stays there. Of
  /// a ForeignFile it can be a device's name on Windows, so take only a
  /// regular file for found.
  std::filesystem::path file_name;
  LegacyLocation location;
  friend bool operator==(const LegacyPath&, const LegacyPath&) = default;
};

/// Why a stored text names no file.
enum class LegacyPathFault : std::uint8_t {
  /// The session has no text there: v4 failed while it saved.
  empty,
  /// Over max_legacy_text_bytes.
  too_long,
  invalid_utf8,
  /// A folder, or on Windows a name with a colon in it.
  no_file_name,
};

/// What `stored` names in a session that lies in `session_folder`.
///
/// `\` is `/`. A relative path starts at the session's folder; an absolute one
/// stays what it is (v4 put the session's folder before those too, and never
/// found them). `.` and `..` are taken out of the text, as v4 made them from
/// it, without following links; `..` stops at the root, which on a server is
/// its share, however `session_folder` is written (`\\?\UNC\server\share`). So
/// an OpenableFile is on no other server than the session's. When
/// `session_folder` is relative, so is the result.
[[nodiscard]] std::expected<LegacyPath, LegacyPathFault> resolve_legacy_path(
    std::string_view stored, const std::filesystem::path& session_folder,
    PathStyle style = native_path_style);

/// Where a symbolic link in `folder` leads whose text is `target`: by the rules
/// of a stored path, but it can lead to a folder too. Only a text again: ask
/// before you go on to a NetworkFile. ForeignFile for a text that leads nowhere
/// a stored path could.
[[nodiscard]] LegacyLocation link_target(std::string_view target,
                                         const std::filesystem::path& folder,
                                         PathStyle style = native_path_style);

}  // namespace mov::io
