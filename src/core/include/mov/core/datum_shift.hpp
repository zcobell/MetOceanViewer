// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

/// The series has a unit, but not a length (a wind speed, a temperature), so a
/// vertical offset cannot be added to it. (A series with no unit at all is
/// UnknownUnit.)
struct NotALengthSeries {
  friend constexpr bool operator==(NotALengthSeries,
                                   NotALengthSeries) = default;
};
/// The series has no datum to shift from.
struct UnknownSourceDatum {
  friend constexpr bool operator==(UnknownSourceDatum,
                                   UnknownSourceDatum) = default;
};
using ShiftError = std::variant<UnknownUnit, NotALengthSeries,
                                UnknownSourceDatum, MissingOffset>;

/// Expresses a series in another vertical datum: the source datum is the
/// series' own, and table.offset(from, to) is added to every value (converted
/// to the series' unit). Any datum shifts to any other through the table's MSL
/// pivot.
///
/// Checks, in this order: the series has a unit (UnknownUnit), the unit is a
/// LengthUnit (NotALengthSeries), a datum is engaged (UnknownSourceDatum),
/// then from == to returns the series unchanged, whatever the table holds;
/// then the offset (MissingOffset names `from` before `to`). A missing offset
/// is an error, never zero. The result has datum `to`; Missing and Dry are
/// kept, and a value that overflows becomes Missing.
[[nodiscard]] std::expected<TimeSeries, ShiftError> shift(
    TimeSeries s, VerticalDatum to, const DatumTable& table);

/// The offset is NaN or infinite, or becomes so in the unit of the series.
struct NonFiniteOffset {
  friend constexpr bool operator==(NonFiniteOffset, NonFiniteOffset) = default;
};
using RebaseError = std::variant<UnknownUnit, NotALengthSeries,
                                 UnknownSourceDatum, NonFiniteOffset>;

/// Expresses a series in the datum `onto` by an offset the caller states,
/// where shift takes it from a station's table: `by` (converted to the
/// series' unit) is added to every value, so it is the height of the series'
/// own datum above `onto`. That holds for the series' own datum too: the
/// values move by `by` and the datum stays.
///
/// Checks, in this order: the series has a unit (UnknownUnit), the unit is a
/// LengthUnit (NotALengthSeries), a datum is engaged (UnknownSourceDatum: a
/// datum that is not there is stated with assume_datum), `by` is finite
/// (NonFiniteOffset). Missing and Dry are kept, and a value that overflows
/// becomes Missing.
[[nodiscard]] std::expected<TimeSeries, RebaseError> rebase(TimeSeries s,
                                                            Length by,
                                                            VerticalDatum onto);

}  // namespace mov::core
