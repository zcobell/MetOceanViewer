// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: resolve_legacy_path and link_target on any text, by the
// rules of both systems, from a local folder and from one on a server.
//
// Oracle: no crash; a result on a server other than the session's is never
// OpenableFile, wherever the text and the folder say it is; no result has a
// `..` left under a root; the file name is one plain name.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/io/legacy_path.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace io = mov::io;

void expect(bool ok) {
  if (not ok) {
    std::abort();
  }
}

struct Folder {
  std::string_view path;
  std::string_view server;  // empty: on this computer
  io::PathStyle style;
  bool known = true;  // whether the library can tell where a `..` leads there
};

bool climbs(std::string_view path) {
  return path.ends_with("/..") or path.contains("/../");
}

// The server Windows would ask for `path`, or an empty text: written apart from
// the library's own rules. Any two or more slashes start one, and `?` and `.`
// lead to one by `UNC` or `GLOBALROOT/Device/Mup`.
std::string_view server_of(std::string_view path) {
  if (not path.starts_with("//")) {
    return {};
  }
  const auto next = [&path] {
    path.remove_prefix(std::min(path.find_first_not_of('/'), path.size()));
    const std::string_view part = path.substr(0, path.find('/'));
    path.remove_prefix(part.size());
    return part;
  };
  std::string_view part = next();
  if (part != "?" and part != ".") {
    return part;
  }
  part = next();
  if (mov::core::ascii::equal_ignore_case(part, "GLOBALROOT")) {
    next();
    next();
    return next();
  }
  return mov::core::ascii::equal_ignore_case(part, "UNC") ? next()
                                                          : std::string_view{};
}

std::string text_of(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

void check(const io::LegacyLocation& location, const Folder& folder) {
  if (const auto* const network = std::get_if<io::NetworkFile>(&location)) {
    expect(not network->server.empty());
    // Of the session's own server nobody is asked, unless the folder is spelt
    // so that the library cannot tell which that is.
    expect(not folder.known or not mov::core::ascii::equal_ignore_case(
                                   network->server, folder.server));
    expect(not climbs(network->path.string()));
  }
  if (const auto* const open = std::get_if<io::OpenableFile>(&location)) {
    const std::string path = text_of(open->path);
    expect(not climbs(path));
    const std::string_view server = server_of(path);
    expect(server.empty() or
           mov::core::ascii::equal_ignore_case(server, folder.server));
  }
}

void check(std::string_view text, const Folder& folder) {
  const std::filesystem::path at{folder.path};
  check(io::link_target(text, at, folder.style), folder);
  const auto got = io::resolve_legacy_path(text, at, folder.style);
  if (not got) {
    return;
  }
  check(got->location, folder);
  expect(got->stored == text);
  const std::string name = text_of(got->file_name);
  expect(not name.empty() and name != "." and name != "..");
  expect(not name.contains('/') and not name.contains('\\'));
  expect(folder.style == io::PathStyle::posix or not name.contains(':'));
  if (const auto* const open = std::get_if<io::OpenableFile>(&got->location)) {
    expect(text_of(open->path).ends_with(name));
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  std::string stored(size, '\0');
  std::ranges::transform(
      std::span{data, size}, stored.begin(),
      [](std::uint8_t byte) { return static_cast<char>(byte); });
  constexpr std::array folders{
      Folder{.path = "/users/u/s", .server = "", .style = io::PathStyle::posix},
      Folder{.path = "/", .server = "", .style = io::PathStyle::posix},
      Folder{.path = "C:/u/s", .server = "", .style = io::PathStyle::windows},
      Folder{.path = "//host/share/s",
             .server = "host",
             .style = io::PathStyle::windows},
      Folder{.path = R"(\\?\UNC\host\share\s)",
             .server = "host",
             .style = io::PathStyle::windows},
      Folder{.path = R"(\\.\UNC\host\share\s)",
             .server = "host",
             .style = io::PathStyle::windows},
      Folder{.path = "///host/share",
             .server = "host",
             .style = io::PathStyle::windows,
             .known = false},
      Folder{
          .path = "///host/share", .server = "", .style = io::PathStyle::posix},
      Folder{.path = R"(\\?\GLOBALROOT\Device\Mup\host\share)",
             .server = "host",
             .style = io::PathStyle::windows,
             .known = false},
  };
  for (const Folder& folder : folders) {
    check(stored, folder);
  }
  return 0;
}
