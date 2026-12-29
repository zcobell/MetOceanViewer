// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/adjusted_table.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/vector_columns.hpp"

namespace mov::view {

AdjustedTable::AdjustedTable(std::shared_ptr<const core::StationTable> table,
                             core::SeriesSettings settings)
    : table_{std::move(table)}, settings_{std::move(settings)} {
  const std::span<const core::SeriesMeta> schema = table_->schema();
  assert(settings_.columns().size() == schema.size());
  series_ = core::to_vector(
      std::views::iota(std::size_t{0}, schema.size()) |
      std::views::transform([&](std::size_t k) {
        const core::ColumnIndex column{k};
        return AdjustedSeries{
            core::adjusted_meta(schema[k], settings_.column(column)), column};
      }));
  // Of the components in the units that the user states. A shift of one
  // component says nothing of the wind, so none reaches it.
  std::ranges::transform(
      core::derived_columns(core::stated_schema(schema, settings_)),
      std::back_inserter(series_), [](const core::DerivedColumn& column) {
        return AdjustedSeries{column.meta(), column};
      });
}

const AdjustedSeries* AdjustedTable::find(
    const core::QuantityId& quantity) const& noexcept {
  const auto found = std::ranges::find(
      series_, core::token(quantity),
      [](const AdjustedSeries& s) { return core::token(s.meta().quantity()); });
  return found != series_.end() ? &*found : nullptr;
}

core::TimeSeries AdjustedTable::values(core::StationIndex station,
                                       const AdjustedSeries& series) const {
  // Neither a table's times nor a shift that SeriesSettings took reach the end
  // of the times. If one ever did, value() throws.
  return std::visit(
      core::Overloaded{[&](core::ColumnIndex column) {
                         return core::adjusted(table_->series(station, column),
                                               settings_, column)
                             .value();
                       },
                       [&](const core::DerivedColumn& column) {
                         return core::shift_time(
                                    core::derive(*table_, station, column),
                                    settings_.later())
                             .value();
                       }},
      series.from_);
}

bool AdjustedTable::has_value(core::StationIndex station,
                              const AdjustedSeries& series) const {
  return std::visit(
      core::Overloaded{[&](core::ColumnIndex column) {
                         return std::ranges::any_of(
                             table_->column(station, column),
                             &core::Sample::is_value);
                       },
                       [&](const core::DerivedColumn& column) {
                         const core::TimeSeries computed =
                             core::derive(*table_, station, column);
                         return std::ranges::any_of(computed.samples(),
                                                    &core::Sample::is_value);
                       }},
      series.from_);
}

std::optional<core::TimeRange> AdjustedTable::times(
    core::StationIndex station) const {
  const std::span<const core::Time> axis = table_->times(station);
  if (axis.empty()) {
    return std::nullopt;
  }
  // Half-open, so the last time needs a millisecond more.
  const auto range = core::TimeRange::make(
      axis.front() + settings_.later(),
      axis.back() + settings_.later() + std::chrono::milliseconds{1});
  return range ? std::optional{*range} : std::nullopt;
}

}  // namespace mov::view
