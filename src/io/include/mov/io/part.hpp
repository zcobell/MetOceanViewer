// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Parts and their merge (docs/providers-design.md §4.3, §5.4): what a
// provider parser returns for one unit of a fetch, column by column, and the
// left-biased union that folds a fetch's parts in plan order. In io because
// the parsers build parts; fetch re-exports the names.

#include <compare>
#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/io/read.hpp"

namespace mov::io {

/// A part's column: the identity of its series' quantity (the registry
/// Quantity, or the GenericQuantity's token and standard name), so a
/// predicted water level (water_level_prediction) and an observed one
/// (water_level) are two columns. Ordered by kind (generic before
/// registry), token and standard name, so it is a map key.
struct ColumnKey {
  core::QuantityId quantity;

  /// The key of a series: its metadata's quantity.
  [[nodiscard]] static ColumnKey of(const core::TimeSeries& series) {
    return ColumnKey{.quantity = series.meta().quantity()};
  }

  friend bool operator==(const ColumnKey&, const ColumnKey&) = default;
  friend std::strong_ordering operator<=>(const ColumnKey& a,
                                          const ColumnKey& b);
};

/// The quantity's token ("water_level"): for a Warning's subject only.
[[nodiscard]] std::string format(const ColumnKey& key);

/// A second series of a quantity the part already has.
struct DuplicateColumn {
  ColumnKey column;
  friend bool operator==(const DuplicateColumn&,
                         const DuplicateColumn&) = default;
};

/// One unit's data by column: each column a core::TimeSeries (strictly
/// increasing times, its own metadata), keyed by its own quantity, so a key
/// cannot disagree with its series. The empty part is the identity of
/// combine.
class Part {
 public:
  using Columns = std::map<ColumnKey, core::TimeSeries>;

  Part() = default;
  Part(const Part&) = default;
  Part& operator=(const Part&) = default;
  /// noexcept, though MSVC's std::map move may allocate (a new head node):
  /// a move that may throw is a copy wherever std::move_if_noexcept
  /// decides (vector growth, the providers' futures), and a Part may hold
  /// years of NDBC rows. A failed allocation here ends the process.
  Part(Part&&) noexcept = default;
  Part& operator=(Part&&) noexcept = default;
  ~Part() = default;

  /// Adds a series under ColumnKey::of(series); DuplicateColumn when the
  /// part has its quantity already (the part is unchanged).
  [[nodiscard]] std::expected<void, DuplicateColumn> insert(
      core::TimeSeries series);

  /// The columns of `other` that this part has not (std::map::merge): of a
  /// repeated column this part's series stays, whole, and `other` is left with
  /// its own. combine unites the rows instead.
  void merge(Part&& other) { columns_.merge(std::move(other.columns_)); }

  [[nodiscard]] const Columns& columns() const& noexcept { return columns_; }
  const Columns& columns() && = delete;
  /// The columns, moved out.
  [[nodiscard]] Columns into_columns() && noexcept {
    return std::move(columns_);
  }

  [[nodiscard]] bool empty() const noexcept { return columns_.empty(); }

  friend bool operator==(const Part&, const Part&) = default;

 private:
  friend struct PartAccess;
  Columns columns_;
};

// What a QFuture result needs to move rather than copy (move_if_noexcept;
// providers::take_finished asserts it).
static_assert(std::is_nothrow_move_constructible_v<Part> and
              std::is_nothrow_move_assignable_v<Part>);

/// Two parts disagree on a column's unit and neither converts to the other
/// (either may be unset).
struct UnitMismatch {
  ColumnKey column;
  std::optional<core::Unit> first{};
  std::optional<core::Unit> other{};
  friend bool operator==(const UnitMismatch&, const UnitMismatch&) = default;
};

/// Two parts disagree on a column's quantity, label or datum.
struct MetaMismatch {
  ColumnKey column;
  friend bool operator==(const MetaMismatch&, const MetaMismatch&) = default;
};

/// Why two parts do not merge.
using MergeError = std::variant<UnitMismatch, MetaMismatch>;

/// Rows that lost to an earlier part's row at the same time, by column: a
/// monoid under + with {} as identity, so the count of a fold does not
/// depend on how it is bracketed.
struct DropTally {
  std::map<ColumnKey, std::size_t> dropped;

  friend DropTally operator+(DropTally a, const DropTally& b);
  friend bool operator==(const DropTally&, const DropTally&) = default;
};

/// A combine's result: the union and the rows it dropped.
struct Combined {
  Part part;
  DropTally dropped;
};

/// The union of two parts, column by column. A column in one part only is
/// taken as it is. A column in both: first the quantity, label and datum
/// must agree (MetaMismatch; the metas-agree law), then b's values are
/// converted exactly to a's unit (core::conversion; a value that becomes
/// non-finite is Missing; an incompatible or one-sided unit is
/// UnitMismatch); the rows are the union by time where a's row wins on equal
/// times (left bias), so the result keeps a's metadata. Associative, with
/// Part{} as identity, when each column has one unit; with a conversion,
/// folding in plan order (always to the first part's unit) defines the
/// result. When every row of b is after every row of a the union is an
/// append (the common case: disjoint windows in order). O(rows of a and b).
[[nodiscard]] std::expected<Combined, MergeError> combine(Part a, Part b);

/// combine folded over `parts` from the left, starting from Part{}, with
/// the same result; one duplicate_times_dropped warning per column that
/// dropped rows (subject: format(key)), in key order. Each column is built
/// once at the end, so parts in time order cost O(total rows).
[[nodiscard]] std::expected<Read<Part>, MergeError> fold(
    std::vector<Part> parts);

/// `s` in the unit of `first` (the rule of every fold here: the first
/// part's unit wins): equal units, or none on either side, need nothing; a
/// one-sided or incompatible unit is UnitMismatch, keyed by `first`'s
/// quantity. A value that becomes non-finite is Missing (core::convert).
/// The metas-agree law is the caller's to check.
[[nodiscard]] std::expected<core::TimeSeries, UnitMismatch> to_unit_of(
    const core::SeriesMeta& first, core::TimeSeries s);
/// The same for daily values; a statistic the conversion cannot carry
/// (core::StatisticNotConvertible: a sum or deviation under an offset) is
/// UnitMismatch too.
[[nodiscard]] std::expected<core::DailySeries, UnitMismatch> to_unit_of(
    const core::SeriesMeta& first, core::DailySeries s);

/// Daily series folded as fold folds parts: in order, the left-biased union
/// by day (an earlier series' day wins), each later series first checked
/// against `first` for quantity, label, datum and statistic (MetaMismatch)
/// and converted to its unit (to_unit_of). The result keeps `first`'s
/// metadata and statistic; dropped days are one duplicate_times_dropped
/// (subject: the quantity's token). Associative when every series has one
/// unit, with an empty series of `first`'s metadata as identity. Series in
/// time order cost O(total days); k that overlap cost up to k passes over the
/// days so far.
[[nodiscard]] std::expected<Read<core::DailySeries>, MergeError> fold_daily(
    const core::DailySeries& first, std::vector<core::DailySeries> rest);

/// The part with only the rows in `range` (core::slice): for a file whose
/// name does not say which year it holds (NDBC's latest-month file), so rows
/// outside the request neither reach the merge nor count as duplicates.
[[nodiscard]] Part clip(Part part, core::TimeRange range);

}  // namespace mov::io
