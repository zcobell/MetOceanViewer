// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/shift_example.hpp"

#include <optional>
#include <variant>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/project_summary.hpp"

namespace mov::view {

std::optional<ShiftExample> shift_example(const ColumnExtremes& extremes,
                                          const core::SeriesMeta& meta,
                                          const core::ColumnSettings& settings,
                                          core::UnitSystem units) {
  const core::SeriesMeta stated = core::stated_meta(meta, settings.stated);
  if ((not settings.shift and not settings.scale) or
      core::is_direction(stated.quantity())) {
    return std::nullopt;
  }
  // The highest of the file, which it stays unless the scale is negative.
  const double highest = extremes.highest.value;
  ShiftExample out{.station = extremes.highest.station,
                   .before = highest,
                   .after = core::adjusted_value(highest, meta, settings),
                   .unit = stated.unit()};
  if (const auto* const length =
          out.unit ? std::get_if<core::LengthUnit>(&*out.unit) : nullptr;
      length != nullptr and core::is_height(stated)) {
    const core::LengthUnit own = *length;
    const core::LengthUnit shown = core::units_of(units).length;
    out.before = core::Length::in(out.before, own).as(shown);
    out.after = core::Length::in(out.after, own).as(shown);
    out.unit = shown;
  }
  if (const auto* const rebase =
          settings.shift ? std::get_if<core::Rebase>(&*settings.shift)
                         : nullptr) {
    out.datums = {.before = rebase->from, .after = rebase->onto};
  }
  return out;
}

}  // namespace mov::view
