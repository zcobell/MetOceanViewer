// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/legacy_path.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/detail/text.hpp"

namespace mov::io {

namespace {

using namespace std::string_view_literals;

// Where a path starts: what no `..` leaves. `text` ends in '/' unless it is
// empty.
struct Root {
  enum class Kind : std::uint8_t {
    none,     // a relative path
    local,    // "/" (POSIX), "C:/" (Windows)
    server,   // "//server/share/"; of a folder also "//?/UNC/server/share/"
    foreign,  // names nothing here; see ForeignFile
  };
  Kind kind;
  std::string text{};
  std::string_view server{};
  std::string_view rest;  // what follows it
};

std::string with_slashes(std::string_view text) {
  std::string out{text};
  std::ranges::replace(out, '\\', '/');
  return out;
}

// `text` cut before its first '/'; `rest` starts after it.
struct Cut {
  std::string_view head;
  std::string_view rest;
};
Cut cut_at_slash(std::string_view text) {
  const std::size_t at = text.find('/');
  return at == std::string_view::npos
             ? Cut{.head = text, .rest = {}}
             : Cut{.head = text.substr(0, at), .rest = text.substr(at + 1)};
}

bool is_dots(std::string_view part) { return part == "." or part == ".."; }

// "server/share/rest" after `prefix`. `//?/` and `//./` are Windows's own names
// for devices and long paths, not servers, and no server or share is called
// `..`.
Root server_root(std::string_view prefix, std::string_view text) {
  const auto [server, after] = cut_at_slash(text);
  const auto [share, rest] = cut_at_slash(after);
  if (server.empty() or server == "?" or is_dots(server) or is_dots(share)) {
    return {.kind = Root::Kind::foreign, .rest = after};
  }
  std::string root = std::string{prefix} + std::string{server} + "/";
  if (not share.empty()) {
    root += std::string{share} + "/";
  }
  return {.kind = Root::Kind::server,
          .text = std::move(root),
          .server = server,
          .rest = rest};
}

bool has_drive(std::string_view text) {
  return text.size() >= 2 and core::ascii::is_alpha(text[0]) and text[1] == ':';
}

Root root_of(std::string_view text, PathStyle style) {
  const bool windows = style == PathStyle::windows;
  // Exactly two slashes name a server; POSIX reads three and more as one.
  if (text.starts_with("//") and not text.starts_with("///") and
      text.size() > 2) {
    return server_root("//", text.substr(2));
  }
  if (text.starts_with('/')) {
    return windows ? Root{.kind = Root::Kind::foreign, .rest = text.substr(1)}
                   : Root{.kind = Root::Kind::local,
                          .text = "/",
                          .rest = text.substr(1)};
  }
  if (has_drive(text)) {
    const std::string_view rest = text.substr(2);
    if (windows and rest.starts_with('/')) {
      return {.kind = Root::Kind::local,
              .text = std::string{text.substr(0, 2)} + "/",
              .rest = rest};
    }
    // "C:run.imeds" is, on Windows, a file in the folder last used on C:; on
    // POSIX it is a file name like any other.
    if (windows or rest.empty() or rest.starts_with('/')) {
      return {.kind = Root::Kind::foreign, .rest = rest};
    }
  }
  return {.kind = Root::Kind::none, .rest = text};
}

bool starts_like(std::string_view text, std::string_view start) {
  return core::ascii::equal_ignore_case(text.substr(0, start.size()), start);
}

// The folder of the session, by Windows's rules. It is a folder a file was
// opened in, so it may start with what no stored path may: `//?/` or `//./`
// before a drive, a volume or `UNC/server/share`, or a path without its drive.
// Of any other start it is not known where a `..` leads: foreign.
Root windows_folder_root(std::string_view folder) {
  if (folder.starts_with("//?/") or folder.starts_with("//./")) {
    const auto [device, rest] = cut_at_slash(folder.substr(4));
    const std::string_view prefix =
        folder.substr(0, folder.size() - rest.size());
    if (core::ascii::equal_ignore_case(device, "UNC")) {
      return server_root(prefix, rest);
    }
    const bool known = (has_drive(device) and device.size() == 2) or
                       starts_like(device, "Volume{");
    return {
        .kind = known ? Root::Kind::local : Root::Kind::foreign,
        .text = std::string{folder.substr(0, 4)} + std::string{device} + "/",
        .rest = rest};
  }
  if (folder.starts_with("//")) {
    return root_of(folder, PathStyle::windows);
  }
  if (folder.starts_with('/')) {
    return {.kind = Root::Kind::local, .text = "/", .rest = folder.substr(1)};
  }
  // "C:s" is a folder below the one last used on C:, of which nothing is
  // known: its `..` stop at the drive.
  if (has_drive(folder) and not folder.substr(2).starts_with('/')) {
    return {.kind = Root::Kind::local,
            .text = std::string{folder.substr(0, 2)},
            .rest = folder.substr(2)};
  }
  return root_of(folder, PathStyle::windows);
}

Root folder_root(std::string_view folder, PathStyle style) {
  if (style == PathStyle::windows) {
    return windows_folder_root(folder);
  }
  // A drive is a name like any other here.
  return has_drive(folder) ? Root{.kind = Root::Kind::none, .rest = folder}
                           : root_of(folder, style);
}

// Appends the parts of `path` to `parts`, taking `.` and `..` out. Under a
// root `..` stops there; without one it stays in front.
void append_parts(std::vector<std::string_view>& parts, std::string_view path,
                  bool rooted) {
  for (const std::string_view part : detail::split_on(path, '/')) {
    if (part.empty() or part == ".") {
      continue;
    }
    const bool up = part == "..";
    if (up and not parts.empty() and parts.back() != "..") {
      parts.pop_back();
    } else if (not up or not rooted) {
      parts.push_back(part);
    }
  }
}

// char8_t: the bytes are UTF-8 on Windows too, not the code page's.
std::filesystem::path as_path(std::string_view text) {
  return std::filesystem::path{std::u8string{text.begin(), text.end()}};
}
std::filesystem::path as_path(std::string_view root,
                              const std::vector<std::string_view>& parts) {
  return as_path(std::string{root} + core::joined(parts, "/"));
}

std::string_view without_trailing(std::string_view text,
                                  std::string_view characters) {
  // npos + 1 is 0: nothing but them.
  return text.substr(0, text.find_last_not_of(characters) + 1);
}

// Whether Windows takes a part of a path for something else than a name in its
// folder: a device, whatever follows its first dot, or, since it drops dots
// and blanks at the end, nothing at all.
bool is_no_windows_name(std::string_view part) {
  constexpr std::array devices{"CON"sv, "PRN"sv,    "AUX"sv,
                               "NUL"sv, "CONIN$"sv, "CONOUT$"sv};
  // The superscripts count as digits there.
  constexpr std::array ports{"1"sv, "2"sv,        "3"sv,        "4"sv,
                             "5"sv, "6"sv,        "7"sv,        "8"sv,
                             "9"sv, "\xc2\xb9"sv, "\xc2\xb2"sv, "\xc2\xb3"sv};
  if (is_dots(part) or part.empty()) {
    return false;
  }
  const std::string_view stem =
      without_trailing(part.substr(0, part.find('.')), " ");
  const bool port = (starts_like(stem, "COM") or starts_like(stem, "LPT")) and
                    std::ranges::contains(ports, stem.substr(3));
  return port or without_trailing(part, ". ").empty() or
         std::ranges::any_of(devices, [stem](std::string_view device) {
           return core::ascii::equal_ignore_case(stem, device);
         });
}

// Whether what follows the root can lead to a file by Windows's rules: no
// colon (past the drive it is no path Windows has, nor v4 wrote), no device.
bool is_windows_path(std::string_view rest) {
  return not rest.contains(':') and
         std::ranges::none_of(detail::split_on(rest, '/'), is_no_windows_name);
}

// The last part of a path, when a file can have that name.
std::optional<std::string_view> file_name_of(std::string_view rest,
                                             PathStyle style) {
  const std::string_view name = rest.substr(rest.rfind('/') + 1);
  const bool plain = not name.empty() and not is_dots(name);
  // A colon in a Windows name asks for a stream of the file, or a drive.
  const bool colon = style == PathStyle::windows and name.contains(':');
  return plain and not colon ? std::optional{name} : std::nullopt;
}

LegacyLocation locate(const Root& root, const std::filesystem::path& folder,
                      PathStyle style) {
  if (root.kind == Root::Kind::foreign or
      (style == PathStyle::windows and not is_windows_path(root.rest))) {
    return ForeignFile{};
  }
  // Not generic_u8string: libstdc++'s drops one of two leading slashes.
  const std::u8string native = folder.u8string();
  const std::string bytes{native.begin(), native.end()};
  const std::string text =
      style == PathStyle::windows ? with_slashes(bytes) : bytes;
  const Root home = folder_root(text, style);

  std::vector<std::string_view> parts;
  if (root.kind == Root::Kind::none) {
    if (home.kind == Root::Kind::foreign) {
      return ForeignFile{};
    }
    const bool rooted = home.kind != Root::Kind::none;
    append_parts(parts, home.rest, rooted);
    append_parts(parts, root.rest, rooted);
    return OpenableFile{.path = as_path(home.text, parts)};
  }
  append_parts(parts, root.rest, true);
  auto path = as_path(root.text, parts);
  if (root.kind == Root::Kind::server and
      not core::ascii::equal_ignore_case(root.server, home.server)) {
    return NetworkFile{.path = std::move(path),
                       .server = std::string{root.server}};
  }
  return OpenableFile{.path = std::move(path)};
}

}  // namespace

std::expected<LegacyPath, LegacyPathFault> resolve_legacy_path(
    std::string_view stored, const std::filesystem::path& session_folder,
    PathStyle style) {
  if (stored.empty()) {
    return std::unexpected{LegacyPathFault::empty};
  }
  if (stored.size() > max_legacy_text_bytes) {
    return std::unexpected{LegacyPathFault::too_long};
  }
  if (not core::is_valid_utf8(stored)) {
    return std::unexpected{LegacyPathFault::invalid_utf8};
  }
  const std::string text = with_slashes(stored);
  const Root root = root_of(text, style);
  const auto name = file_name_of(root.rest, style);
  if (not name) {
    return std::unexpected{LegacyPathFault::no_file_name};
  }
  return LegacyPath{.stored = std::string{stored},
                    .file_name = as_path(*name),
                    .location = locate(root, session_folder, style)};
}

LegacyLocation link_target(std::string_view target,
                           const std::filesystem::path& folder,
                           PathStyle style) {
  if (target.empty() or target.size() > max_legacy_text_bytes or
      not core::is_valid_utf8(target)) {
    return ForeignFile{};
  }
  // Elsewhere than on Windows a link can have a `\\` in a name.
  const std::string text =
      style == PathStyle::windows ? with_slashes(target) : std::string{target};
  return locate(root_of(text, style), folder, style);
}

}  // namespace mov::io
