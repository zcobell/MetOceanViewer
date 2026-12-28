// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <chrono>
#include <optional>

#include "mov/app/project_layer.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_settings.hpp"

/// The words for a project layer's settings (docs/phase6-design.md §2.1), in
/// the Data tab, the layer's menu, its dialogs and the chart's legend. Heights
/// are in the display units, everything else in the series' own.
namespace mov::app::layer_words {

/// `value` with three decimals at most and none that is 0: "0.12". A smaller
/// one keeps its first two digits.
[[nodiscard]] QString amount(const QLocale& locale, double value);
/// The same with its sign, "+0.12", and the unit's symbol, if any: "+0.12 m".
[[nodiscard]] QString signed_amount(const QLocale& locale, double value,
                                    const std::optional<core::Unit>& unit);

/// How long: "1 h 30 min". Precondition: `time` is not negative.
[[nodiscard]] QString length_of_time(const QLocale& locale,
                                     std::chrono::milliseconds time);

/// The shift of the series that `meta` says the file has: "raised 0.12 m",
/// "+0.12 m, now MLLW", "+1 m/s". Empty for none.
[[nodiscard]] QString shift(const QLocale& locale, const core::SeriesMeta& meta,
                            const view::ColumnSettings& settings,
                            core::UnitSystem units);
/// "1 h later", "30 min earlier"; empty for none.
[[nodiscard]] QString later(const QLocale& locale,
                            std::chrono::milliseconds later);

/// What a series' legend adds to its name: its shift and its layer's, "raised
/// 0.12 m, 1 h later". Empty for a series as it was read.
[[nodiscard]] QString legend_note(const QLocale& locale,
                                  const core::SeriesMeta& meta,
                                  const view::SeriesSettings& settings,
                                  core::ColumnIndex column,
                                  core::UnitSystem units);

/// The second line of the layer's row: what it is used as, then how it is
/// shifted, or else the datum of its heights: "Model · NAVD88", "Model · raised
/// 0.12 m, 1 h later", "Observations · datum not stated". The shift of a series
/// that is no height has its name: "Wind speed +1 m/s". A layer without heights
/// has no datum to tell. Of a layer of marks, `facts`.
[[nodiscard]] QString row_line(const QLocale& locale, const ProjectLayer& layer,
                               core::UnitSystem units);
/// The layer's shift, for its menu: "+0.12 m", "+0.12 m, 1 h later"; empty for
/// none.
[[nodiscard]] QString menu_shift(const QLocale& locale,
                                 const ProjectLayer& layer,
                                 core::UnitSystem units);

/// Why settings cannot be applied, and what to do instead.
[[nodiscard]] QString fault(view::SettingsFault fault);

/// "12 stations · Jul 1 – Jul 3, 2015"; "116 marks · 13 dry".
[[nodiscard]] QString facts(const QLocale& locale, const ProjectLayer& layer);

}  // namespace mov::app::layer_words
