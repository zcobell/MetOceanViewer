// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/legacy_path.hpp"

#include <algorithm>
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

// Where a path starts. `root` ends in '/' unless it is empty.
struct Root {
  enum class Kind : std::uint8_t {
    none,     // a relative path
    local,    // "/" (POSIX), "C:/" (Windows)
    server,   // "//server/share/"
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

// "//server/share/rest"; `text` starts after the two slashes. `//?/` and
// `//./` are Windows's own names for devices and long paths, not servers, and
// no server or share is called `..`.
Root server_root(std::string_view text) {
  const auto [server, after] = cut_at_slash(text);
  const auto [share, rest] = cut_at_slash(after);
  if (server == "?" or is_dots(server) or is_dots(share)) {
    return {.kind = Root::Kind::foreign, .rest = after};
  }
  std::string root = "//" + std::string{server} + "/";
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
    return server_root(text.substr(2));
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

// The folder of the session as a root and what follows. It is a folder a file
// was opened in, so what no stored path may start with is its root all the
// same: `//?/C:/`, or a Windows path without its drive.
Root folder_root(std::string_view folder, PathStyle style) {
  Root root = root_of(folder, style);
  if (root.kind != Root::Kind::foreign) {
    return root;
  }
  if (folder.starts_with("//")) {
    root.rest = cut_at_slash(root.rest).rest;
  }
  root.kind = Root::Kind::local;
  root.text = folder.substr(0, folder.size() - root.rest.size());
  return root;
}

// Appends the parts of `path` to `parts`, taking `.` and `..` out. Under a
// root `..` stops there; without one it stays in front.
void append_parts(std::vector<std::string_view>& parts, std::string_view path,
                  bool rooted) {
  for (const std::string_view part : detail::split_on(path, '/')) {
    if (part.empty() or part == ".") {
      continue;
    }
    if (part != "..") {
      parts.push_back(part);
    } else if (not parts.empty() and parts.back() != "..") {
      parts.pop_back();
    } else if (not rooted) {
      parts.push_back(part);
    }
  }
}

std::filesystem::path as_path(std::string_view root,
                              const std::vector<std::string_view>& parts) {
  const std::string text = std::string{root} + core::joined(parts, "/");
  // char8_t: the bytes are UTF-8 on Windows too, not the code page's.
  return std::filesystem::path{std::u8string{text.begin(), text.end()}};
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
  // A colon past the drive is no path Windows has (nor v4 wrote).
  if (root.kind == Root::Kind::foreign or
      (style == PathStyle::windows and root.rest.contains(':'))) {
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
                    .file_name = std::string{*name},
                    .location = locate(root, session_folder, style)};
}

}  // namespace mov::io
