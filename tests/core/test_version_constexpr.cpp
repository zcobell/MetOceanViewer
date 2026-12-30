// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks: compile-time in mov_core_tests_constexpr, run-time
// in mov_core_tests_relaxed_constexpr (see mov_add_test in
// tests/CMakeLists.txt).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <compare>
#include <functional>
#include <optional>
#include <string_view>

#include "mov/core/version.hpp"
#include "mov/test/must.hpp"

using mov::core::parse_version;
using mov::core::PreRelease;
using mov::core::VersionNumber;
using Stage = mov::core::PreRelease::Stage;

namespace {

/// The version `text` names, which must be one.
constexpr VersionNumber version_of(std::string_view text) {
  return mov::test::must(parse_version(text));
}

}  // namespace

TEST_CASE("parse_version accepts major.minor.patch", "[core][version]") {
  STATIC_REQUIRE(parse_version("5.0.0") == VersionNumber{.major_version = 5,
                                                         .minor_version = 0,
                                                         .patch_version = 0});
  STATIC_REQUIRE(parse_version("10.20.300") ==
                 VersionNumber{.major_version = 10,
                               .minor_version = 20,
                               .patch_version = 300});
  STATIC_REQUIRE(parse_version("1.2.3") < parse_version("1.10.0"));
}

TEST_CASE("parse_version rejects anything else", "[core][version]") {
  STATIC_REQUIRE(parse_version("") == std::nullopt);
  STATIC_REQUIRE(parse_version("5") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5..0") == std::nullopt);
  STATIC_REQUIRE(parse_version("-5.0.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0 ") == std::nullopt);
  STATIC_REQUIRE(parse_version("1234567890.0.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("05.0.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.00.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.01") == std::nullopt);
}

TEST_CASE("a pre-release is numbered from 1, in at most 9 digits",
          "[core][version]") {
  STATIC_REQUIRE(PreRelease::make(Stage::beta, 1).has_value());
  STATIC_REQUIRE(PreRelease::make(Stage::beta, 999'999'999).has_value());
  STATIC_REQUIRE(PreRelease::make(Stage::beta, 0) == std::nullopt);
  STATIC_REQUIRE(PreRelease::make(Stage::beta, -1) == std::nullopt);
  STATIC_REQUIRE(PreRelease::make(Stage::beta, 1'000'000'000) == std::nullopt);
}

TEST_CASE("parse_version reads alpha, beta and rc", "[core][version]") {
  STATIC_REQUIRE(
      parse_version("5.0.0-beta.1") ==
      VersionNumber{.major_version = 5,
                    .minor_version = 0,
                    .patch_version = 0,
                    .pre_release = PreRelease::make(Stage::beta, 1)});
  STATIC_REQUIRE(version_of("5.0.0-alpha.20").pre_release ==
                 PreRelease::make(Stage::alpha, 20));
  STATIC_REQUIRE(version_of("5.0.0-rc.3").pre_release ==
                 PreRelease::make(Stage::rc, 3));
  STATIC_REQUIRE(version_of("5.0.0").pre_release == std::nullopt);
}

TEST_CASE("parse_version rejects any other suffix", "[core][version]") {
  STATIC_REQUIRE(parse_version("5.0.0-") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.0") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.01") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.-1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.1.2") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.1234567890") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-Beta.1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-dev.1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-.1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0.beta.1") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0.0-beta.1+build") == std::nullopt);
  STATIC_REQUIRE(parse_version("5.0-beta.1") == std::nullopt);
  STATIC_REQUIRE(parse_version("-beta.1") == std::nullopt);
}

TEST_CASE("versions are ordered as SemVer orders them", "[core][version]") {
  // Each before the next.
  static constexpr std::array ascending{
      version_of("4.5.1"),         version_of("5.0.0-alpha.1"),
      version_of("5.0.0-alpha.9"), version_of("5.0.0-beta.1"),
      version_of("5.0.0-beta.2"),  version_of("5.0.0-beta.10"),
      version_of("5.0.0-rc.1"),    version_of("5.0.0"),
      version_of("5.0.1-alpha.1"), version_of("5.0.1")};
  STATIC_REQUIRE(std::ranges::adjacent_find(
                     ascending, std::not_fn(std::less{})) == ascending.end());
  STATIC_REQUIRE(version_of("5.0.0") > version_of("5.0.0-beta.1"));
  STATIC_REQUIRE((version_of("5.0.0-beta.1") <=> version_of("5.0.0-beta.1")) ==
                 std::strong_ordering::equal);
}

TEST_CASE("an update is newer, and a pre-release only for who runs one",
          "[core][version]") {
  STATIC_REQUIRE(version_of("5.0.1").is_update_for(version_of("5.0.0")));
  STATIC_REQUIRE_FALSE(version_of("5.0.0").is_update_for(version_of("5.0.0")));
  STATIC_REQUIRE_FALSE(version_of("4.5.1").is_update_for(version_of("5.0.0")));
  // Someone on a release is told of releases only.
  STATIC_REQUIRE_FALSE(
      version_of("5.1.0-rc.1").is_update_for(version_of("5.0.0")));
  // Someone on a beta: of the release, and of a newer beta.
  STATIC_REQUIRE(version_of("5.0.0").is_update_for(version_of("5.0.0-beta.1")));
  STATIC_REQUIRE(
      version_of("5.0.0-beta.2").is_update_for(version_of("5.0.0-beta.1")));
  STATIC_REQUIRE_FALSE(
      version_of("5.0.0-beta.1").is_update_for(version_of("5.0.0-beta.1")));
  STATIC_REQUIRE_FALSE(
      version_of("5.0.0-alpha.9").is_update_for(version_of("5.0.0-beta.1")));
}
