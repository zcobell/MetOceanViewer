// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include <algorithm>
#include <chrono>
#include <expected>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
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
#include "mov/io/error.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"

namespace mov::fetch::gauge {

namespace {

namespace cg = core::gauge;
using Pieces = std::map<cg::SeriesKey, std::vector<cg::Answered>>;

/// The pieces of each series of `keys`, in plan order.
Pieces by_key(std::vector<cg::Answer> parts, const cg::SeriesKeys& keys) {
  Pieces pieces;
  // A loop with a word: a map's key cannot be moved out of a view of it.
  for (cg::Answer& part : parts) {
    while (not part.empty()) {
      auto node = part.extract(part.begin());
      if (keys.contains(node.key())) {
        pieces[std::move(node.key())].push_back(std::move(node.mapped()));
      }
    }
  }
  return pieces;
}

/// What the pieces that say `member` agree on: all of them by `join`, which
/// gives nullopt for two that contradict each other. nullopt then; else the
/// member, itself nullopt when no piece says it.
template <class T, class Join>
std::optional<std::optional<T>> agreed(const std::vector<cg::Answered>& pieces,
                                       std::optional<T> cg::Answered::* member,
                                       Join join) {
  using Agreed = std::optional<std::optional<T>>;
  return std::ranges::fold_left(
      pieces | std::views::transform(member), Agreed{std::in_place},
      [&join](Agreed all, const std::optional<T>& next) -> Agreed {
        if (not all or not next) {
          return all;
        }
        if (not *all) {
          return Agreed{next};
        }
        auto both = std::invoke(join, **all, *next);
        return both ? Agreed{std::move(both)} : Agreed{};
      });
}

/// One series of its pieces, by the rules io::fold has for a column.
std::expected<io::Read<cg::Answered>, Error> joined(
    const cg::SeriesKey& key, std::vector<cg::Answered> pieces,
    core::TimeRange range) {
  auto zero = agreed(pieces, &cg::Answered::zero, &cg::Zero::joined);
  const auto mean_over =
      agreed(pieces, &cg::Answered::mean_over,
             [](std::chrono::seconds a, std::chrono::seconds b) {
               return a == b ? std::optional{a} : std::nullopt;
             });
  if (not zero or not mean_over) {
    return std::unexpected{
        Error{io::FormatError{.code = io::FormatErrc::inconsistent_metadata,
                              .subject = std::string{key.view()}}}};
  }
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
                      .zero = *std::move(zero),
                      .mean_over = *mean_over},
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
                                                const cg::SeriesKeys& keys,
                                                core::TimeRange range,
                                                const core::StopToken& stop) {
  io::Read<cg::Answer> out;
  for (auto& [key, pieces] : by_key(std::move(parts), keys)) {
    if (stop.stop_requested()) {
      return std::unexpected{Error{core::Cancelled{}}};
    }
    auto series = joined(key, std::move(pieces), range);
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
