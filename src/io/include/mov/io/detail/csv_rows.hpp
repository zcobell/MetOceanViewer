// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <expected>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <tuple>

#include "mov/core/joined.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"

namespace mov::io::detail {

/// Writes `text` and then each of `rows` as `append_row(text, row)` has it,
/// `rows_at_once` at a time. `stop` is asked before each piece, the first
/// included: then Cancelled. A failed stream ends it too, and is left to the
/// caller, which has it.
template <class Row, class AppendRow>
[[nodiscard]] std::expected<void, Error> write_rows(
    std::ostream& out, std::string text, std::span<const Row> rows,
    std::size_t rows_at_once, AppendRow append_row,
    const core::StopToken& stop) {
  ChunkSink sink{out, stop};
  const auto write_piece = [&](std::size_t piece) {
    const auto rest = rows.subspan(piece * rows_at_once);
    core::append_joined(text, rest.first(std::min(rest.size(), rows_at_once)),
                        "", append_row);
    return sink(text);
  };
  const std::size_t further = rows.size() / rows_at_once;
  // Ends at the first piece that is not written. The last may be empty.
  std::ignore = std::ranges::all_of(
      std::views::iota(std::size_t{0}, further + 1), write_piece);
  return sink.body_result();
}

}  // namespace mov::io::detail
