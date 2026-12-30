// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <string>

#include "mov/core/version.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"

TEST_CASE("version() and running_version() agree", "[core][version]") {
  const mov::core::RunningVersion running = mov::core::running_version();
  CHECK(mov::core::parse_running_version(mov::core::version()) == running);
  CHECK(mov::core::to_string(running) == mov::core::version());
}

TEST_CASE("to_string writes what parse_version reads", "[core][version]") {
  const mov::core::VersionNumber number{
      .major_version = 12, .minor_version = 0, .patch_version = 345};
  CHECK(mov::core::to_string(number) == "12.0.345");
  CHECK(mov::core::parse_version(mov::core::to_string(number)) == number);

  for (const char* text : {"5.0.0-alpha.1", "5.0.0-beta.10", "5.0.0-rc.2"}) {
    const auto parsed = mov::test::must(mov::core::parse_version(text));
    CHECK(mov::core::to_string(parsed) == text);
  }
  for (const char* text :
       {"5.0.0", "5.0.0-beta.1", "5.1.0-dev", "5.0.0-dev+0a1b2c3"}) {
    const auto parsed = mov::test::must(mov::core::parse_running_version(text));
    CHECK(mov::core::to_string(parsed) == text);
  }
}

TEST_CASE("parse_version reads the committed seed corpus",
          "[core][version][fixture]") {
  std::ifstream file{mov::test::fixture("core/parse_version/release.txt")};
  REQUIRE(file.is_open());
  std::string text;
  std::getline(file, text);
  CHECK(mov::core::parse_version(text) ==
        mov::core::VersionNumber{
            .major_version = 4, .minor_version = 5, .patch_version = 1});
}
