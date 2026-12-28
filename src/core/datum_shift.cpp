// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/datum_shift.hpp"

#include <expected>
#include <optional>
#include <utility>
#include <variant>

#include "core_access.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/finite.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "series_rebuild.hpp"

namespace mov::core {

namespace {

// What a move to another datum needs of a series: its length unit, its own
// datum, and the metadata it has afterwards.
struct Move {
  LengthUnit unit;
  DatumRewrite rewrite;
};

// The checks shift and rebase share, in their pinned order.
template <class Error>
std::expected<Move, Error> move_to(const SeriesMeta& meta, VerticalDatum to) {
  const std::optional<Unit>& unit = meta.unit();
  if (not unit) {
    return std::unexpected{Error{UnknownUnit{}}};
  }
  const LengthUnit* length = std::get_if<LengthUnit>(&*unit);
  if (length == nullptr) {
    return std::unexpected{Error{NotALengthSeries{}}};
  }
  std::optional<DatumRewrite> rewrite =
      meta.rewrite_datum(detail::CoreAccess::key(), to);
  if (not rewrite) {
    return std::unexpected{Error{UnknownSourceDatum{}}};
  }
  return Move{.unit = *length, .rewrite = *std::move(rewrite)};
}

// `offset` is in the unit of the series.
TimeSeries moved(TimeSeries s, double offset, SeriesMeta meta) {
  TimeSeriesParts parts =
      detail::mapped(std::move(s), Affine{.scale = 1.0, .offset = offset});
  parts.meta = std::move(meta);
  return detail::assembled(std::move(parts));
}

}  // namespace

std::expected<TimeSeries, ShiftError> shift(TimeSeries s, VerticalDatum to,
                                            const DatumTable& table) {
  auto move = move_to<ShiftError>(s.meta(), to);
  if (not move) {
    return std::unexpected{move.error()};
  }
  if (move->rewrite.from == to) {
    return s;
  }
  const auto offset = table.offset(move->rewrite.from, to);
  if (not offset) {
    return std::unexpected{ShiftError{offset.error()}};
  }
  return moved(std::move(s), offset->as(move->unit),
               std::move(move->rewrite.meta));
}

std::expected<TimeSeries, RebaseError> rebase(TimeSeries s, Length by,
                                              VerticalDatum onto) {
  auto move = move_to<RebaseError>(s.meta(), onto);
  if (not move) {
    return std::unexpected{move.error()};
  }
  const double offset = by.as(move->unit);
  if (not is_finite(offset)) {
    return std::unexpected{RebaseError{NonFiniteOffset{}}};
  }
  return moved(std::move(s), offset, std::move(move->rewrite.meta));
}

}  // namespace mov::core
