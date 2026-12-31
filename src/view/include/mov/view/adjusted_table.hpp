// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/vector_columns.hpp"
#include "mov/view/series_origin.hpp"

namespace mov::view {

/// A series that each station of a layer has: a column of its file with what
/// the user says of it, or one computed from two columns. AdjustedTable makes
/// them.
class AdjustedSeries {
 public:
  /// With the quantity, the unit and the datum that the user states, on the
  /// datum that the heights were put on.
  [[nodiscard]] const core::SeriesMeta& meta() const& noexcept { return meta_; }
  [[nodiscard]] const core::SeriesMeta& meta() const&& = delete;
  /// The file's column; nullopt for a computed series.
  [[nodiscard]] std::optional<core::ColumnIndex> column() const noexcept {
    const auto* const column = std::get_if<core::ColumnIndex>(&from_);
    return column != nullptr ? std::optional{*column} : std::nullopt;
  }
  /// The column, or the two that it is computed from.
  [[nodiscard]] SeriesOrigin origin() const {
    return std::visit(
        core::Overloaded{[](core::ColumnIndex column) -> SeriesOrigin {
                           return FromColumn{column};
                         },
                         [](const core::DerivedColumn& column) -> SeriesOrigin {
                           return FromComponents{column.components()};
                         }},
        from_);
  }

 private:
  friend class AdjustedTable;

  AdjustedSeries(core::SeriesMeta meta,
                 std::variant<core::ColumnIndex, core::DerivedColumn> from)
      : meta_{std::move(meta)}, from_{std::move(from)} {}

  core::SeriesMeta meta_;
  std::variant<core::ColumnIndex, core::DerivedColumn> from_;
};

/// A layer's stations as the user has them (docs/phase6-design.md section 2.2):
/// the file's table, shared and unchanged, and the settings of its series.
/// Whoever pairs, compares or draws a layer's series takes them from here:
/// `StationTable::column_of` and `series` know neither a quantity that the user
/// stated nor a shift. A value that does not change; a copy shares it.
class AdjustedTable {
 public:
  /// Preconditions: `table` is not null, and `settings` were made with its
  /// schema.
  AdjustedTable(std::shared_ptr<const core::StationTable> table,
                const core::SeriesSettings& settings)
      : made_{make(std::move(table), settings)} {}

  /// The file's columns in their order, then those computed from them
  /// (core::derived_columns).
  [[nodiscard]] std::span<const AdjustedSeries> series() const& noexcept {
    return made_->series;
  }
  [[nodiscard]] std::span<const AdjustedSeries> series() const&& = delete;
  /// The series of `quantity`, by its token; null without one.
  [[nodiscard]] const AdjustedSeries* find(
      const core::QuantityId& quantity) const& noexcept;
  [[nodiscard]] const AdjustedSeries* find(
      const core::QuantityId& quantity) const&& = delete;

  /// The number of stations.
  [[nodiscard]] std::size_t size() const noexcept {
    return made_->table->size();
  }

  // Preconditions below: `station` is below size(), and `series` is one of
  // series().

  [[nodiscard]] core::Location location(core::StationIndex station) const {
    return made_->table->station(station).location;
  }
  /// The samples of `series` at `station`, with every setting applied. Copies
  /// them: O(n), for the pool.
  [[nodiscard]] core::TimeSeries values(core::StationIndex station,
                                        const AdjustedSeries& series) const;
  /// Whether `series` has a value at `station`: a file has every column at
  /// every station, also where nothing was measured. It stops at the first
  /// value.
  [[nodiscard]] bool has_value(core::StationIndex station,
                               const AdjustedSeries& series) const;
  /// Whether it has one in `within`. The times are looked at first: of a
  /// station of another time no value is read.
  [[nodiscard]] bool has_value(core::StationIndex station,
                               const AdjustedSeries& series,
                               const core::TimeRange& within) const;
  /// From the station's first time to its last, which is in the range; nullopt
  /// without a time.
  [[nodiscard]] std::optional<core::TimeRange> times(
      core::StationIndex station) const;

  /// Of the same table, not of an equal one, with equal settings.
  friend bool operator==(const AdjustedTable& a, const AdjustedTable& b) {
    return a.made_.pointer() == b.made_.pointer() or
           (a.made_->table == b.made_->table and
            a.made_->settings == b.made_->settings);
  }

 private:
  struct Made {
    std::shared_ptr<const core::StationTable> table;
    core::SeriesSettings settings;
    std::vector<AdjustedSeries> series;  // made of the other two
  };

  [[nodiscard]] static Made make(
      std::shared_ptr<const core::StationTable> table,
      const core::SeriesSettings& settings);

  [[nodiscard]] bool has_value(core::StationIndex station,
                               const AdjustedSeries& series,
                               const core::SampleSpan& samples) const;

  core::Shared<Made> made_;
};

}  // namespace mov::view
