// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include <algorithm>
#include <expected>
#include <iterator>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/finish.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"

namespace mov::fetch::gauge {

namespace {

namespace cg = core::gauge;
using Pieces = std::map<cg::SeriesKey, std::vector<cg::Answered>>;

/// Each series' pieces, in plan order.
Pieces by_key(std::vector<cg::Answer> parts) {
  Pieces pieces;
  // A loop with a word: a map's key cannot be moved out of a view of it.
  for (cg::Answer& part : parts) {
    while (not part.empty()) {
      auto node = part.extract(part.begin());
      pieces[std::move(node.key())].push_back(std::move(node.mapped()));
    }
  }
  return pieces;
}

/// The first engaged `member` among the pieces.
template <class T>
std::optional<T> first_of(const std::vector<cg::Answered>& pieces,
                          std::optional<T> cg::Answered::* member) {
  const auto found =
      std::ranges::find_if(pieces, [member](const cg::Answered& piece) {
        return (piece.*member).has_value();
      });
  return found == pieces.end() ? std::nullopt : (*found).*member;
}

/// One series of its pieces, by the rules io::fold has for a column.
std::expected<io::Read<cg::Answered>, Error> joined(
    std::vector<cg::Answered> pieces, core::TimeRange range) {
  auto zero = first_of(pieces, &cg::Answered::zero);
  const auto mean_over = first_of(pieces, &cg::Answered::mean_over);
  std::vector<io::Part> columns;
  columns.reserve(pieces.size());
  for (cg::Answered& piece : pieces) {
    io::Part column;
    // The first column of an empty part is never a duplicate.
    std::ignore = column.insert(std::move(piece.series));
    columns.push_back(std::move(column));
  }
  return fold_parts(std::move(columns))
      .and_then([&](io::Read<io::Part> whole)
                    -> std::expected<io::Read<cg::Answered>, Error> {
        auto series = columns_of(std::move(whole.value));
        return io::Read<cg::Answered>{
            .value = {.series = core::slice(std::move(series.front()), range),
                      .zero = std::move(zero),
                      .mean_over = mean_over},
            .warnings = std::move(whole.warnings)};
      });
}

}  // namespace

bool has_rows(const cg::Answer& answer) noexcept {
  return std::ranges::any_of(answer, [](const auto& entry) {
    return not entry.second.series.empty();
  });
}

std::expected<io::Read<cg::Answer>, Error> join(std::vector<cg::Answer> parts,
                                                core::TimeRange range,
                                                const core::StopToken& stop) {
  io::Read<cg::Answer> out;
  for (auto& [key, pieces] : by_key(std::move(parts))) {
    if (stop.stop_requested()) {
      return std::unexpected{Error{core::Cancelled{}}};
    }
    auto series = joined(std::move(pieces), range);
    if (not series) {
      return std::unexpected{std::move(series).error()};
    }
    std::ranges::move(series->warnings, std::back_inserter(out.warnings));
    if (not series->value.series.empty()) {
      out.value.emplace(key, std::move(series->value));
    }
  }
  if (out.value.empty()) {
    return std::unexpected{Error{NoData{}}};
  }
  return out;
}

}  // namespace mov::fetch::gauge
