// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/file_name.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <string>
#include <string_view>

#include "mov/core/ascii.hpp"

namespace mov::core {

namespace {

[[nodiscard]] std::uint32_t fnv_1a(std::string_view text) {
  constexpr std::uint32_t offset_basis = 2166136261U;
  constexpr std::uint32_t prime = 16777619U;
  return std::accumulate(
      text.begin(), text.end(), offset_basis, [](std::uint32_t hash, char c) {
        return (hash ^ static_cast<unsigned char>(c)) * prime;
      });
}

[[nodiscard]] std::string escaped(std::string_view text) {
  return std::accumulate(
      text.begin(), text.end(), std::string{}, [](std::string out, char c) {
        if (ascii::is_alnum(c) or c == '_' or c == '-') {
          out += c;
        } else {
          out += std::format("~{:02X}", static_cast<unsigned char>(c));
        }
        return out;
      });
}

// Two such ids can differ in case alone, and be one name to a file system that
// folds it.
[[nodiscard]] bool has_both_cases(std::string_view id) {
  return std::ranges::any_of(id,
                             [](char c) { return ascii::to_lower(c) != c; }) and
         std::ranges::any_of(id,
                             [](char c) { return ascii::to_upper(c) != c; });
}

}  // namespace

std::string in_file_name(std::string_view id) {
  constexpr std::size_t hash_bytes = 9;  // '~' and eight digits
  std::string name = escaped(id);
  if (name.size() > max_id_in_file_name or has_both_cases(id)) {
    name.resize(std::min(name.size(), max_id_in_file_name - hash_bytes));
    name += std::format("~{:08X}", fnv_1a(id));
  }
  return name;
}

}  // namespace mov::core
