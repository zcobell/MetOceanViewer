// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/io/legacy_path.hpp"

namespace {

namespace io = mov::io;
using io::LegacyPathFault;
using io::PathStyle;

// Not generic_u8string: libstdc++'s drops one of two leading slashes.
std::string utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

[[nodiscard]] std::string in_words(const io::LegacyLocation& location) {
  return std::visit(
      mov::core::Overloaded{
          [](const io::OpenableFile& f) { return "open " + utf8(f.path); },
          [](const io::NetworkFile& f) {
            return "ask " + f.server + " " + utf8(f.path);
          },
          [](const io::ForeignFile&) { return std::string{"foreign"}; }},
      location);
}

// Where `stored` lies, seen from `folder`, as text: "open <path>",
// "ask <server> <path>", "foreign", or the fault.
std::string located(std::string_view stored, std::string_view folder,
                    PathStyle style) {
  const auto path = io::resolve_legacy_path(
      stored,
      std::filesystem::path{std::u8string{folder.begin(), folder.end()}},
      style);
  if (not path) {
    switch (path.error()) {
      case LegacyPathFault::empty:
        return "empty";
      case LegacyPathFault::too_long:
        return "too long";
      case LegacyPathFault::invalid_utf8:
        return "not UTF-8";
      case LegacyPathFault::no_file_name:
        return "no file name";
    }
  }
  CHECK(path->stored == stored);
  return in_words(path->location);
}

// What is stored, in which folder, and where that is.
using Case = std::tuple<std::string_view, std::string_view, std::string_view>;

void check_all(const std::vector<Case>& cases, PathStyle style) {
  for (const auto& [stored, folder, expected] : cases) {
    INFO(stored << " in " << folder);
    CHECK(located(stored, folder, style) == expected);
  }
}

}  // namespace

TEST_CASE("legacy path: macOS and Linux", "[io][legacy_session]") {
  check_all(
      {
          // Relative to the session, `.` and `..` taken out of the text.
          {"a.imeds", "/users/u/s", "open /users/u/s/a.imeds"},
          {"../data/a.imeds", "/users/u/s", "open /users/u/data/a.imeds"},
          {"./x/../a.imeds", "/users/u/s", "open /users/u/s/a.imeds"},
          {"../../../../a.imeds", "/users/u", "open /a.imeds"},
          {"a.imeds", "/", "open /a.imeds"},
          // A session named without its folder, or by a relative path.
          {"a.imeds", "", "open a.imeds"},
          {"../a.imeds", "", "open ../a.imeds"},
          {"../a.imeds", "s", "open a.imeds"},
          {"../../a.imeds", "s", "open ../a.imeds"},
          {"../a.imeds", "../s", "open ../a.imeds"},
          {"../../a.imeds", "../s", "open ../../a.imeds"},
          // Written on Windows.
          {R"(..\data\a.imeds)", "/users/u/s", "open /users/u/data/a.imeds"},
          {R"(C:\data\a.imeds)", "/users/u/s", "foreign"},
          {"C:/data/a.imeds", "/users/u/s", "foreign"},
          // A letter and a colon can start a file name here.
          {"C:a.imeds", "/users/u/s", "open /users/u/s/C:a.imeds"},
          // Absolute paths stay absolute (B20).
          {"/data/a.imeds", "/users/u/s", "open /data/a.imeds"},
          {"/data/../../a.imeds", "/users/u/s", "open /a.imeds"},
          {"///data/a.imeds", "/users/u/s", "open /data/a.imeds"},
          // Servers.
          {"//host/share/a.imeds", "/users/u/s",
           "ask host //host/share/a.imeds"},
          {R"(\\host\share\a.imeds)", "/users/u/s",
           "ask host //host/share/a.imeds"},
          {"//host/share/../../../a.imeds", "/users/u/s",
           "ask host //host/share/a.imeds"},
          {R"(\\?\C:\a.imeds)", "/users/u/s", "foreign"},
          {"//../share/a.imeds", "/users/u/s", "foreign"},
          {"//host/../a.imeds", "/users/u/s", "foreign"},
          {R"(\\.\COM1)", "/users/u/s", "foreign"},
          // Three slashes are one, before the folder too.
          {"../../../evil/x/a.imeds", "///host/share/s",
           "open /evil/x/a.imeds"},
          {"../../../evil/x/a.imeds", "//host/share/s",
           "open //host/share/evil/x/a.imeds"},
          // A folder may have a name that says something on Windows only.
          {"../a.imeds", "C:/s", "open C:/a.imeds"},
          {"../data/CON.imeds", "/users/u/s", "open /users/u/data/CON.imeds"},
      },
      PathStyle::posix);
}

TEST_CASE("legacy path: Windows", "[io][legacy_session]") {
  check_all(
      {
          {"../data/a.imeds", "C:/u/s", "open C:/u/data/a.imeds"},
          {"../data/a.imeds", R"(C:\u\s)", "open C:/u/data/a.imeds"},
          {"../../../a.imeds", "C:/u", "open C:/a.imeds"},
          {R"(D:\data\a.imeds)", "C:/u/s", "open D:/data/a.imeds"},
          {"d:/data/./a.imeds", "C:/u/s", "open d:/data/a.imeds"},
          // Without its drive a path depends on where the program stands.
          {"/data/a.imeds", "C:/u/s", "foreign"},
          {"D:a.imeds", "C:/u/s", "foreign"},
          // Two literals, for `??/` is a trigraph.
          {"/?"
           "?/UNC/host/share/a.imeds",
           "C:/u/s", "foreign"},
          {"///host/share/a.imeds", "C:/u/s", "foreign"},
          // Devices and long paths.
          {R"(\\?\UNC\host\share\a.imeds)", "C:/u/s", "foreign"},
          {R"(\\.\pipe\a.imeds)", "C:/u/s", "foreign"},
          // A drive or a stream inside a path.
          {"../D:/a.imeds", "C:/u/s", "foreign"},
          {"a.imeds:stream", "C:/u/s", "no file name"},
          // Another server than the session's is asked about; its own is not.
          {R"(\\host\share\a.imeds)", "C:/u/s",
           "ask host //host/share/a.imeds"},
          {R"(\\host\share\a.imeds)", R"(\\other\share\s)",
           "ask host //host/share/a.imeds"},
          {R"(\\HOST\data\a.imeds)", R"(\\host\share\s)",
           "open //HOST/data/a.imeds"},
          {"../data/a.imeds", R"(\\host\share\s)",
           "open //host/share/data/a.imeds"},
          {"../../../../a.imeds", R"(\\host\share\s)",
           "open //host/share/a.imeds"},
          // A mixed spelling of two slashes is two slashes to Windows.
          {R"(\/host\share/a.imeds)", "C:/u/s",
           "ask host //host/share/a.imeds"},
          // Sessions opened by a long path or without a drive.
          {"../a.imeds", R"(\\?\C:\u\s)", "open //?/C:/u/a.imeds"},
          {"../../../a.imeds", R"(\\?\C:\u)", "open //?/C:/a.imeds"},
          {"../a.imeds", "/u/s", "open /u/a.imeds"},
      },
      PathStyle::windows);
}

TEST_CASE("legacy path: no `..` leaves the server of the session",
          "[io][legacy_session][regression]") {
  constexpr std::string_view climbing = "../../../evil/x/a.imeds";
  check_all(
      {
          {climbing, R"(\\host\share\s)", "open //host/share/evil/x/a.imeds"},
          {climbing, R"(\\?\UNC\host\share\s)",
           "open //?/UNC/host/share/evil/x/a.imeds"},
          {climbing, R"(\\.\unc\host\share\s)",
           "open //./unc/host/share/evil/x/a.imeds"},
          {"../../../../../../evil/x/a.imeds", R"(\\?\UNC\host\share\s)",
           "open //?/UNC/host/share/evil/x/a.imeds"},
          {climbing, R"(\\?\UNC\host)", "open //?/UNC/host/evil/x/a.imeds"},
          // Its server is the session's by either name.
          {R"(\\HOST\data\a.imeds)", R"(\\?\UNC\host\share\s)",
           "open //HOST/data/a.imeds"},
          {R"(\\evil\x\a.imeds)", R"(\\?\UNC\host\share\s)",
           "ask evil //evil/x/a.imeds"},
          // Folders whose root is not known: nothing is relative to them.
          {climbing, "///host/share/s", "foreign"},
          {"a.imeds", "///host/share/s", "foreign"},
          {"a.imeds", R"(\\?\GLOBALROOT\Device\Mup\host\share)", "foreign"},
          {"a.imeds", R"(\\host\..\s)", "foreign"},
          {"a.imeds", R"(\\?\UNC\..\share)", "foreign"},
          {"D:/a.imeds", "///host/share/s", "open D:/a.imeds"},
          {climbing, R"(\\?\Volume{0a}\u\s)",
           "open //?/Volume{0a}/evil/x/a.imeds"},
      },
      PathStyle::windows);
}

TEST_CASE("legacy path: the names Windows keeps for devices",
          "[io][legacy_session]") {
  for (const std::string_view stored :
       {"CON", "../data/nul", "nul.imeds", "Aux.61.nc", "PRN.", "COM1 .nc",
        "lpt9. .", "COM\xc2\xb9.nc", "conin$", "x/CONOUT$.nc", "CON/a.imeds",
        "//host/share/con.nc", "a/... /b.nc", "a/.. /b.nc"}) {
    INFO(stored);
    CHECK(located(stored, "C:/u/s", PathStyle::windows) == "foreign");
    CHECK(located(stored, "/u/s", PathStyle::posix) != "foreign");
  }
  for (const std::string_view stored : {"CONSOLE.nc", "COM0.nc", "COM10.nc",
                                        "COM.nc", "LPT", "a.con", " CON.nc"}) {
    INFO(stored);
    CHECK(located(stored, "C:/u", PathStyle::windows) ==
          "open C:/u/" + std::string{stored});
  }
}

TEST_CASE("legacy path: texts that name no file", "[io][legacy_session]") {
  for (const PathStyle style : {PathStyle::posix, PathStyle::windows}) {
    CHECK(located("", "/s", style) == "empty");
    for (const std::string_view folder :
         {".", "..", "/", "//", "../", "data/", "data/..", "C:", "C:/",
          "//host", "//host/", "//host/share"}) {
      INFO(folder);
      CHECK(located(folder, "/s", style) == "no file name");
    }
    CHECK(located("a\xff.imeds", "/s", style) == "not UTF-8");
    CHECK(located(std::string(io::max_legacy_text_bytes, 'a'), "s",
                  PathStyle::posix)
              .starts_with("open s/aaa"));
    CHECK(located(std::string(io::max_legacy_text_bytes + 1, 'a'), "s",
                  style) == "too long");
  }
}

TEST_CASE("legacy path: the file name is one plain name",
          "[io][legacy_session]") {
  const auto name = [](std::string_view stored, PathStyle style) {
    const auto path = io::resolve_legacy_path(stored, "/s", style);
    return path ? utf8(path->file_name) : std::string{"none"};
  };
  CHECK(name(R"(C:\data\run.61)", PathStyle::posix) == "run.61");
  CHECK(name(R"(C:run.61)", PathStyle::windows) == "run.61");
  CHECK(name("../a/K\xc3\xbcste.imeds", PathStyle::posix) ==
        "K\xc3\xbcste.imeds");
  CHECK(name(R"(\\host\share\a.nc)", PathStyle::windows) == "a.nc");
}

TEST_CASE("legacy path: this system's style is the default",
          "[io][legacy_session]") {
  const std::filesystem::path folder{"s"};
  CHECK(io::resolve_legacy_path("C:/a.nc", folder) ==
        io::resolve_legacy_path("C:/a.nc", folder, io::native_path_style));
  CHECK(io::resolve_legacy_path("C:/a.nc", folder, PathStyle::posix) !=
        io::resolve_legacy_path("C:/a.nc", folder, PathStyle::windows));
}

TEST_CASE("legacy path: where a link leads", "[io][legacy_session]") {
  const auto leads = [](std::string_view target, std::string_view folder,
                        PathStyle style) {
    return in_words(io::link_target(
        target,
        std::filesystem::path{std::u8string{folder.begin(), folder.end()}},
        style));
  };
  constexpr auto posix = PathStyle::posix;
  CHECK(leads("a.imeds", "/u/s", posix) == "open /u/s/a.imeds");
  // A link can lead to a folder, and to the root.
  CHECK(leads("../data/", "/u/s", posix) == "open /u/data");
  CHECK(leads("..", "/u/s", posix) == "open /u");
  CHECK(leads("/", "/u/s", posix) == "open /");
  CHECK(leads("//evil/share/a", "/u/s", posix) == "ask evil //evil/share/a");
  // A name here, whatever it is on Windows.
  CHECK(leads(R"(\\evil\share)", "/u", posix) == R"(open /u/\\evil\share)");
  CHECK(leads("", "/u", posix) == "foreign");
  CHECK(leads("\xff", "/u", posix) == "foreign");

  constexpr auto windows = PathStyle::windows;
  CHECK(leads(R"(\\evil\share\a)", R"(C:\u)", windows) ==
        "ask evil //evil/share/a");
  CHECK(leads(R"(D:\data)", R"(C:\u)", windows) == "open D:/data");
  CHECK(leads(R"(..\a)", R"(C:\u\s)", windows) == "open C:/u/a");
  // On the server that the session is on, but no other.
  CHECK(leads(R"(\\nas\runs\a)", R"(\\nas\s)", windows) == "open //nas/runs/a");
  // Windows's own names, which can hide a server.
  CHECK(leads(R"(\\?\UNC\evil\share)", R"(C:\u)", windows) == "foreign");
  CHECK(leads(R"(\??\UNC\evil\share)", R"(C:\u)", windows) == "foreign");
}
