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

AdjustedTable::Made AdjustedTable::make(
    std::shared_ptr<const core::StationTable> table,
    const core::SeriesSettings& settings) {
  const std::span<const core::SeriesMeta> schema = table->schema();
  assert(settings.columns().size() == schema.size());
  std::vector<AdjustedSeries> series = core::to_vector(
      std::views::iota(std::size_t{0}, schema.size()) |
      std::views::transform([&](std::size_t k) {
        const core::ColumnIndex column{k};
        return AdjustedSeries{
            core::adjusted_meta(schema[k], settings.column(column)), column};
      }));
  // Of the components in the units that the user states. A shift of one
  // component says nothing of the wind, so none reaches it.
  std::ranges::transform(
      core::derived_columns(core::stated_schema(schema, settings)),
      std::back_inserter(series), [](const core::DerivedColumn& column) {
        return AdjustedSeries{column.meta(), column};
      });
  return {.table = std::move(table),
          .settings = settings,
          .series = std::move(series)};
}

const AdjustedSeries* AdjustedTable::find(
    const core::QuantityId& quantity) const& noexcept {
  const auto found = std::ranges::find(
      made_->series, core::token(quantity),
      [](const AdjustedSeries& s) { return core::token(s.meta().quantity()); });
  return found != made_->series.end() ? &*found : nullptr;
}

core::TimeSeries AdjustedTable::values(core::StationIndex station,
                                       const AdjustedSeries& series) const {
  // Neither a table's times nor a shift that SeriesSettings took reach the end
  // of the times. If one ever did, value() throws.
  return std::visit(
      core::Overloaded{[&](core::ColumnIndex column) {
                         return core::adjusted(
                                    made_->table->series(station, column),
                                    made_->settings, column)
                             .value();
                       },
                       [&](const core::DerivedColumn& column) {
                         return core::shift_time(core::derive(*made_->table,
                                                              station, column),
                                                 made_->settings.later())
                             .value();
                       }},
      series.from_);
}

bool AdjustedTable::has_value(core::StationIndex station,
                              const AdjustedSeries& series) const {
  return has_value(
      station, series,
      core::SampleSpan{.first = 0,
                       .count = made_->table->times(station).size()});
}

bool AdjustedTable::has_value(core::StationIndex station,
                              const AdjustedSeries& series,
                              const core::TimeRange& within) const {
  const std::span<const core::Time> axis = made_->table->times(station);
  const auto place_of = [&axis,
                         later = made_->settings.later()](core::Time time) {
    const auto at = std::ranges::lower_bound(
        axis, time, {}, [later](core::Time t) { return t + later; });
    return static_cast<std::size_t>(at - axis.begin());
  };
  const std::size_t first = place_of(within.begin());
  return has_value(station, series,
                   core::SampleSpan{.first = first,
                                    .count = place_of(within.end()) - first});
}

bool AdjustedTable::has_value(core::StationIndex station,
                              const AdjustedSeries& series,
                              const core::SampleSpan& samples) const {
  return std::visit(
      core::Overloaded{[&](core::ColumnIndex column) {
                         return std::ranges::any_of(
                             made_->table->column(station, column)
                                 .subspan(samples.first, samples.count),
                             &core::Sample::is_value);
                       },
                       [&](const core::DerivedColumn& column) {
                         return core::has_value(*made_->table, station, column,
                                                samples);
                       }},
      series.from_);
}

std::optional<core::TimeRange> AdjustedTable::times(
    core::StationIndex station) const {
  const std::span<const core::Time> axis = made_->table->times(station);
  if (axis.empty()) {
    return std::nullopt;
  }
  // Half-open, so the last time needs a millisecond more.
  const auto range = core::TimeRange::make(
      axis.front() + made_->settings.later(),
      axis.back() + made_->settings.later() + std::chrono::milliseconds{1});
  return range ? std::optional{*range} : std::nullopt;
}

}  // namespace mov::view
