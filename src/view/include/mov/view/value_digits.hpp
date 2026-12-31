// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>

#include "mov/core/meta.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/value_axis.hpp"

/// The digits of a value that is read by itself, away from any axis
/// (docs/chart-design.md §7.2).
namespace mov::view {

/// The decimals that the values of a series come with.
struct ValueDigits {
  /// The most that one of them needs: 2 of 12.34 and 12.5. The computed ones
  /// do not count.
  int decimals;
  /// Some were computed, not read off: a third has no last digit.
  bool computed;
  friend constexpr bool operator==(ValueDigits, ValueDigits) = default;
};

/// The digits of `s`. A value is computed when its last digit is more than ten
/// digits below the first of the largest value; what arithmetic leaves behind
/// (0.30000000000000004) is not a digit. A series whose values are all floats
/// has the digits that a float is printed with. O(n).
[[nodiscard]] ValueDigits digits_of(const core::TimeSeries& s);

/// Those of one value.
[[nodiscard]] ValueDigits digits_of(double value);

/// The digits after a conversion by `scale`, which is positive: the fewest
/// decimals that keep steps of the last one apart. 0.01 ft is 0.003 m: 3.
[[nodiscard]] ValueDigits scaled(ValueDigits digits, double scale) noexcept;

/// The digits of a sum or a difference: the finer of the two.
[[nodiscard]] ValueDigits finer(ValueDigits a, ValueDigits b) noexcept;

/// The digits that tell values of `range` apart: those of a pane of the
/// Details panel's height that shows just these.
[[nodiscard]] LabelNotation notation_over(core::ValueRange range);

/// How the values of a series with `digits` are written, `whole` being the
/// range of them all: never with fewer decimals than they come with, and
/// computed ones as notation_over(whole). Scientific from
/// scientific_magnitude up, and for more than max_value_decimals.
[[nodiscard]] LabelNotation notation_of(
    ValueDigits digits, const std::optional<core::ValueRange>& whole);

/// The most decimals that a file's values in `unit` are written with while
/// they are not closer together than that: 3 for metres and 2 for feet, as the
/// networks give them; 3 as well for a unit that is not known.
[[nodiscard]] int display_decimals(const std::optional<core::Unit>& unit);

/// The digits to write a file's values with, `as_read` being those that they
/// have and `unit` theirs. A file may hold whatever a model computed: a third,
/// or 1.934930585 m, which seems to have nine decimals, or a float's seven
/// digits. Beyond display_decimals they tell a reader nothing, so such values
/// are written as computed ones (notation_of): with that many decimals, and
/// more only over a range that needs them.
[[nodiscard]] ValueDigits file_digits(ValueDigits as_read,
                                      const std::optional<core::Unit>& unit);

/// The digits of the values of a column of `meta` once adjusted
/// (core::adjusted), of which `as_read` are the file's (file_digits): a shift
/// adds its own, as an amount of metres or of feet, whichever needs fewer.
/// What a scale makes of them is computed.
/// Asked of the adjusted values themselves, floats that moved would seem
/// computed.
[[nodiscard]] ValueDigits adjusted_digits(ValueDigits as_read,
                                          const core::SeriesMeta& meta,
                                          const core::ColumnSettings& settings);

}  // namespace mov::view
