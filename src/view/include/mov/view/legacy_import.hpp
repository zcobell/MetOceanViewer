// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/view/layer_looks.hpp"
#include "mov/view/run_form.hpp"

/// What becomes of a session of MetOceanViewer 4 (`.mvs`): each of its rows is
/// a file of Add data's list, with what the session says of it filled in, and
/// the layer that is made of the file is given the rest. Only values: nothing
/// here touches a file.
namespace mov::view {

/// What v4 did to the values of a file before it drew them.
struct LegacyDrawing {
  /// v4 drew value * scale + offset. None: the values as they are.
  std::optional<core::Calibration> calibration{};
  /// How much later it was drawn. Of a run, RunSeed::shift says it too: there
  /// it is a question.
  std::chrono::milliseconds shift{0};
  friend bool operator==(const LegacyDrawing&, const LegacyDrawing&) = default;
};

/// What the session took the file for. The file itself decides: these only tell
/// the user where the two differ.
struct LegacyClaims {
  std::optional<io::LegacyKindHint> kind{};
  /// When the run started; none for a file that was taken for no run.
  std::optional<core::Time> start{};
  friend bool operator==(const LegacyClaims&, const LegacyClaims&) = default;
};

/// A row of a session: its files, what is known of them and of the layer, and
/// the settings of it that cannot be used.
struct ImportedRow {
  io::LegacyPath file;
  /// Of a run in ASCII. In `seed` too when it may be looked for without asking.
  std::optional<io::LegacyPath> station_file{};
  /// For the case that the file is a run, which only the file can tell.
  RunSeed seed{};
  LayerLooks looks{};
  LegacyDrawing drawn{};
  LegacyClaims claims{};
  std::vector<io::UnusableSetting> unusable{};
  friend bool operator==(const ImportedRow&, const ImportedRow&) = default;
};
/// v4 wrote a start for every row: the moment that the row was added, when
/// nobody chose one. So a start that is not on a full minute says nothing, and
/// neither does that of a file that is no run.
[[nodiscard]] ImportedRow import_row(io::LegacyRow row);

/// What v4 did to the values and the layer does not have.
struct LostCalibration {
  /// Without a factor of v4's menu, which only changes the unit.
  core::Calibration left;
  /// Why the series does not take it. None: the file has several series, as a
  /// current or a wind has two components, whose speed v4 drew. A factor of
  /// one of them says nothing of it.
  std::optional<core::SettingsFault> fault{};
  friend bool operator==(const LostCalibration&,
                         const LostCalibration&) = default;
};
/// A factor that was kept and is within a thousandth of one of v4's menu, which
/// has another for the unit of the series: typed to change the unit, perhaps.
/// Nobody can tell, so nothing is converted.
struct NearMenuFactor {
  double kept;
  core::Unit from;
  core::Unit to;
  friend bool operator==(const NearMenuFactor&,
                         const NearMenuFactor&) = default;
};
struct ImportedSeries {
  core::SeriesSettings settings;
  std::optional<LostCalibration> lost{};
  std::optional<NearMenuFactor> near_menu{};
  friend bool operator==(const ImportedSeries&,
                         const ImportedSeries&) = default;
};
/// `settings`, those of a file whose table has `schema`, with what v4 did to
/// the values, `drawn`. Mostly v4's factor turned metres into feet: one of its
/// menu that starts from the unit of the series goes, as the display units do
/// that, and the offset is taken for one in the unit that it led to. Any other
/// is the series' scale.
///
/// The time shift of `drawn` is taken for a file that is no run (`is_run`); a
/// run's is in `settings` as the user said it.
/// Precondition: `settings` were made with `schema`.
[[nodiscard]] ImportedSeries imported_series(
    std::span<const core::SeriesMeta> schema,
    const core::SeriesSettings& settings, const LegacyDrawing& drawn,
    bool is_run);

/// The days that a session showed, all of the last one too.
[[nodiscard]] core::TimeRange days_of(const io::LegacyDateRange& dates);

}  // namespace mov::view
