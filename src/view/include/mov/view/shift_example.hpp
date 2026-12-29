// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/project_summary.hpp"

/// What a shift comes to, by the example of one value (docs/phase6-design.md
/// section 2.1): the dialog shows it before the shift is applied.
namespace mov::view {

/// The highest value of a layer's series, without the shift and with it.
struct ShiftExample {
  core::StationIndex station;
  double before;
  double after;
  /// Of both: a height is in the display units, anything else in its own.
  std::optional<core::Unit> unit;
  /// The datum each is above, where the shift changes it.
  struct Datums {
    core::VerticalDatum before;
    core::VerticalDatum after;
    friend constexpr bool operator==(const Datums&, const Datums&) = default;
  };
  std::optional<Datums> datums{};
  friend bool operator==(const ShiftExample&, const ShiftExample&) = default;
};

/// The example of a column with `extremes` that `meta` says the file has.
/// nullopt without a shift, and for a direction, of which no value is the
/// highest. Precondition: SeriesSettings::make took `settings` for it.
[[nodiscard]] std::optional<ShiftExample> shift_example(
    const ColumnExtremes& extremes, const core::SeriesMeta& meta,
    const core::ColumnSettings& settings, core::UnitSystem units);

}  // namespace mov::view
