// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_data.hpp"

#include <algorithm>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/joined.hpp"

namespace mov::view {

std::vector<std::string> add_name_filters() {
  std::vector<std::string_view> patterns;
  for (const FileKindInfo& kind : file_kind_table) {
    for (const auto part : kind.patterns | std::views::split(' ')) {
      const std::string_view pattern{part.begin(), part.end()};
      if (not pattern.empty() and
          std::ranges::find(patterns, pattern) == patterns.end()) {
        patterns.push_back(pattern);
      }
    }
  }
  std::string station_files = "Station files (";
  core::append_joined(station_files, patterns, " ");
  station_files += ')';
  return {std::move(station_files), "All files (*)"};
}

}  // namespace mov::view
