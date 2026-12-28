// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Test-only: reads the expected values that the golden.py scripts under
// tests/fixtures/core write, and the numbers of the fixtures beside them.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <version>

#include "mov/test/fixture.hpp"

namespace mov::test {

[[nodiscard]] inline double parse_number(const std::string& text) {
  double value = 0.0;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
  const auto [end, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  REQUIRE(ec == std::errc{});
  REQUIRE(end == text.data() + text.size());
#else
  // No floating-point from_chars (libc++ defines no __cpp_lib_to_chars). The
  // tests run in the "C" locale, which strtod then reads.
  char* end = nullptr;
  errno = 0;
  value = std::strtod(text.c_str(), &end);
  REQUIRE(errno == 0);
  REQUIRE(end == text.c_str() + text.size());
#endif
  return value;
}

[[nodiscard]] inline std::vector<std::string> split(const std::string& line,
                                                    char separator) {
  std::vector<std::string> fields;
  std::istringstream in{line};
  for (std::string field; std::getline(in, field, separator);) {
    fields.push_back(field);
  }
  return fields;
}

/// The expected values a golden.py wrote for one of its cases: the lines
/// `<case> <key> <value>...` of `<directory>/golden.txt`.
class Golden {
 public:
  Golden(const std::string& directory, const std::string& case_name) {
    std::ifstream file{fixture(directory + "/golden.txt")};
    REQUIRE(file.is_open());
    for (std::string line; std::getline(file, line);) {
      auto fields = split(line, ' ');
      REQUIRE(fields.size() >= 3);
      if (fields[0] != case_name) {
        continue;
      }
      const std::string key = fields[1];
      fields.erase(fields.begin(), fields.begin() + 2);
      values_[key] = std::move(fields);
    }
    REQUIRE(not values_.empty());
  }

  [[nodiscard]] bool has(const std::string& key) const {
    return values_.contains(key);
  }
  [[nodiscard]] const std::string& word(const std::string& key) const {
    return values_.at(key).at(0);
  }
  [[nodiscard]] double number(const std::string& key) const {
    return parse_number(word(key));
  }
  [[nodiscard]] std::size_t count(const std::string& key) const {
    return static_cast<std::size_t>(number(key));
  }
  /// nullopt for the word `none`.
  [[nodiscard]] std::optional<double> maybe_number(
      const std::string& key) const {
    return word(key) == "none" ? std::nullopt
                               : std::optional<double>{number(key)};
  }
  [[nodiscard]] const std::vector<std::string>& words(
      const std::string& key) const {
    return values_.at(key);
  }

 private:
  std::map<std::string, std::vector<std::string>> values_;
};

}  // namespace mov::test
