// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: resolve_legacy_path on any text, by the rules of both
// systems, from a local folder and from one on a server.
//
// Oracle: no crash; a text that names a server (two slashes of either kind)
// is never a file that may be opened unasked, unless the session lies on that
// server; no result has a `..` left under a root; the file name is one plain
// name.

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
};

bool climbs(std::string_view path) {
  return path.ends_with("/..") or path.contains("/../");
}

void check(std::string_view stored, const Folder& folder) {
  const auto got = io::resolve_legacy_path(
      stored, std::filesystem::path{folder.path}, folder.style);
  if (not got) {
    return;
  }
  expect(got->stored == stored);
  const std::string_view name = got->file_name;
  expect(not name.empty() and name != "." and name != "..");
  expect(not name.contains('/') and not name.contains('\\'));
  expect(folder.style == io::PathStyle::posix or not name.contains(':'));

  const auto* const open = std::get_if<io::OpenableFile>(&got->location);
  const auto* const network = std::get_if<io::NetworkFile>(&got->location);
  if (network != nullptr) {
    expect(not network->server.empty());
    expect(not mov::core::ascii::equal_ignore_case(network->server,
                                                   folder.server));
    expect(not climbs(network->path.string()));
  }
  if (open == nullptr) {
    return;
  }
  const std::string path = open->path.string();
  expect(path.ends_with(name) and not climbs(path));
  if (path.starts_with("//")) {
    const std::string_view after = std::string_view{path}.substr(2);
    expect(not folder.server.empty() and
           mov::core::ascii::equal_ignore_case(after.substr(0, after.find('/')),
                                               folder.server));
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
  };
  for (const Folder& folder : folders) {
    check(stored, folder);
  }
  return 0;
}
