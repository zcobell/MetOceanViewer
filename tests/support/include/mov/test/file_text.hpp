// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <utility>

namespace mov::test {

/// The bytes of a file; fails the test if it cannot be opened.
[[nodiscard]] inline std::string file_text(const std::filesystem::path& path) {
  const std::ifstream in{path, std::ios::binary};
  CAPTURE(path.string());
  REQUIRE(in.good());
  std::ostringstream text;
  // An empty file sets the output's failbit, and its text is empty.
  text << in.rdbuf();
  return std::move(text).str();
}

}  // namespace mov::test
