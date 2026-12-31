// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <chrono>
#include <optional>
#include <span>

#include "mov/app/project_layer.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/shift_example.hpp"
#include "mov/view/station_settings.hpp"

/// The words for a project layer's settings (docs/phase6-design.md §2.1), in
/// the Data panel, the layer's menu, its dialogs and the chart's legend.
/// Heights are in the display units, everything else in the series' own.
namespace mov::app::layer_words {

/// `value` with three decimals at most and none that is 0: "0.12". A smaller
/// one keeps its first two digits.
[[nodiscard]] QString amount(const QLocale& locale, double value);
/// `amount`, which has no sign, below zero: with U+2212, as wide as a plus and
/// told from a hyphen, whatever the locale's sign is.
[[nodiscard]] QString below_zero(const QString& amount);
/// amount() with its sign, "+0.12", and the unit's symbol, if any: "+0.12 m".
[[nodiscard]] QString signed_amount(const QLocale& locale, double value,
                                    const std::optional<core::Unit>& unit);

/// How long, in the unit that view::amount_of picks: "90 min", "2 d".
/// Precondition: `time` is not negative.
[[nodiscard]] QString length_of_time(const QLocale& locale,
                                     std::chrono::milliseconds time);

/// The factor of a series: "× 1.05". Empty for none.
[[nodiscard]] QString factor(const QLocale& locale,
                             const core::ColumnSettings& settings);

/// The factor and the shift of the series that `meta` says the file has:
/// "raised 0.12 m", "× 1.05, +0.12 m, now MLLW", "+1 m/s". Empty for none.
[[nodiscard]] QString shift(const QLocale& locale, const core::SeriesMeta& meta,
                            const core::ColumnSettings& settings,
                            core::UnitSystem units);
/// "1 h later", "30 min earlier"; empty for none.
[[nodiscard]] QString later(const QLocale& locale,
                            std::chrono::milliseconds later);

/// What the user stated of the series that `meta` says the file has: "unit m,
/// datum MSL stated by the user". Empty for nothing.
[[nodiscard]] QString stated(const core::SeriesMeta& meta,
                             const core::ColumnStatement& by);

/// What was done to a layer's series: its shift and its layer's, "raised 0.12
/// m, 1 h later", and what was stated of it.
[[nodiscard]] view::SeriesNote series_note(const QLocale& locale,
                                           const core::SeriesMeta& meta,
                                           const core::SeriesSettings& settings,
                                           core::ColumnIndex column,
                                           core::UnitSystem units);

/// The second line of the layer's row: what it is used as, then how it is
/// shifted, or else the datum of its heights: "Model · NAVD88", "Model · raised
/// 0.12 m, 1 h later". That nobody stated the datum is told in any case:
/// "Observations · raised 0.12 m, datum not stated". The shift of a series
/// that is no height has its name: "Wind speed +1 m/s". A layer without heights
/// has no datum to tell. Of a layer of marks, `facts`.
[[nodiscard]] QString row_line(const QLocale& locale, const ProjectLayer& layer,
                               core::UnitSystem units);
/// The layer's factors and shift, for its menu: "+0.12 m", "× 1.05, +0.12 m, 1
/// h later"; empty for none.
[[nodiscard]] QString menu_shift(const QLocale& locale,
                                 const ProjectLayer& layer,
                                 core::UnitSystem units);

/// What a shift comes to: "At Pensacola, the run's highest value goes from 1.82
/// m to 1.94 m.", or, onto another datum, "from 1.82 m above NAVD88 to 1.94 m
/// above MLLW". `station` is the example's.
[[nodiscard]] QString example(const QLocale& locale,
                              const view::ShiftExample& example,
                              const core::FileStation& station,
                              view::LayerRole role);

/// Why settings cannot be applied, and what to do instead.
[[nodiscard]] QString fault(core::SettingsFault fault);

/// "12 stations · Jul 1 – Jul 3, 2015", the days with the layer's shift in
/// time; "116 marks · 13 dry".
[[nodiscard]] QString facts(const QLocale& locale, const ProjectLayer& layer);

/// "3 of 120 stations lie under later layers": of a layer with `rings`, how
/// many have no ring, since enough later layers have a station there. Empty
/// for none.
[[nodiscard]] QString covered(const QLocale& locale,
                              std::span<const view::RingPlace> rings);

/// row_line, facts and covered as one text, each thing once.
[[nodiscard]] QString spoken(const QLocale& locale, const ProjectLayer& layer,
                             core::UnitSystem units,
                             std::span<const view::RingPlace> rings);

}  // namespace mov::app::layer_words
