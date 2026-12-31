// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_data.hpp"

#include <algorithm>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/joined.hpp"

namespace mov::view {

namespace {

[[nodiscard]] bool is_of_stations(const FileKindInfo& kind) {
  return kind.route != AddRoute::import_legacy_session;
}

}  // namespace

std::vector<std::string> legacy_session_name_filters() {
  return {std::format("MetOceanViewer 4 sessions ({})",
                      file_kind(io::FileType::legacy_session).patterns),
          "All files (*)"};
}

std::vector<std::string> add_name_filters() {
  std::vector<std::string_view> patterns;
  for (const FileKindInfo& kind :
       file_kind_table | std::views::filter(is_of_stations)) {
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
  std::vector<std::string> filters = legacy_session_name_filters();
  filters.insert(filters.begin(), std::move(station_files));
  return filters;
}

}  // namespace mov::view
