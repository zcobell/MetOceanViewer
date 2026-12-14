// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cassert>
#include <expected>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/part.hpp"
#include "mov/fetch/spec/finish.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"

namespace mov::fetch {

io::Part parts_of(std::vector<SlotResult<io::Part>> results) {
  io::Part out;
  for (SlotResult<io::Part>& slot : results) {
    auto* part = std::get_if<io::Part>(&slot);
    if (part == nullptr) {
      continue;
    }
    for (auto& [key, series] : std::move(*part).into_columns()) {
      // A repeated column keeps the first slot's.
      if (out.columns().contains(key)) {
        continue;
      }
      [[maybe_unused]] const auto inserted = out.insert(std::move(series));
      assert(inserted.has_value());
    }
  }
  return out;
}

bool part_has_rows(const io::Part& part) noexcept {
  return std::ranges::any_of(part.columns(), [](const auto& column) {
    return not column.second.empty();
  });
}

std::expected<io::Read<io::Part>, Error> fold_parts(
    std::vector<io::Part> parts) {
  auto folded = io::fold(std::move(parts));
  if (not folded) {
    return std::unexpected{lift_merge(std::move(folded).error())};
  }
  return *std::move(folded);
}

std::vector<core::TimeSeries> columns_of(io::Part part) {
  auto columns = std::move(part).into_columns();
  return core::to_vector(
      columns | std::views::values |
      std::views::transform([](core::TimeSeries& s) { return std::move(s); }));
}

}  // namespace mov::fetch
