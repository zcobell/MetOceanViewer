// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <chrono>
#include <optional>
#include <span>
#include <string>

#include "mov/app/import_report.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/view/legacy_import.hpp"

/// The import of a session of MetOceanViewer 4 in words, a line each.
namespace mov::app::import_words {

/// What can be told of `session` before its files are looked at.
[[nodiscard]] ImportReport report(const FoundLegacySession& session);

/// How a file of a session is called wherever it is told of, for a session
/// often names several files alike: "Ivan (fort.61)", or its name alone when
/// the session has no other for it.
[[nodiscard]] QString file_name(const std::string& name,
                                const io::LegacyPath& file);
/// The file's own name, as one line.
[[nodiscard]] QString own_name(const io::LegacyPath& file);

/// The name of the layer that a session calls `name`: one line, no longer than
/// the user could make it. Empty for a blank one.
[[nodiscard]] QString layer_name(const std::string& name);

/// The note that runs moved, for a session with a run that was not shifted.
[[nodiscard]] QString runs_moved();

/// `file` turned out to be of another kind than the session took it for.
[[nodiscard]] QString other_kind(const QString& file,
                                 const io::LegacyKindHint& said,
                                 io::FileType found);
/// `file` says another start of the run than the session.
[[nodiscard]] QString other_start(const QString& file, core::Time said,
                                  core::Time found);
/// The station file of `file` is not where the session has it, or nobody
/// looked.
[[nodiscard]] QString no_station_file(const QString& file,
                                      const io::LegacyPath& station_file);
/// The factor or the shift of the values that the layer of `file`, whose
/// series are `schema`, does not have.
[[nodiscard]] QString lost(const QLocale& locale, const QString& file,
                           std::span<const core::SeriesMeta> schema,
                           const view::LostCalibration& calibration);

/// `file` keeps a factor that may have been typed to change the unit.
[[nodiscard]] QString near_factor(const QLocale& locale, const QString& file,
                                  const view::NearMenuFactor& factor);

/// The days that the session showed are the range now, or why not.
[[nodiscard]] QString range_is(core::TimeRange days);
[[nodiscard]] QString range_stays(core::TimeRange days, const QString& why);

/// Where the session has a file that is not here, for the file's row.
[[nodiscard]] QString not_here(const io::LegacyPath& file);
/// The same of one that is not in the folder `folder` either.
[[nodiscard]] QString not_there(const io::LegacyPath& file,
                                const QString& folder);
/// The same of one that could not be opened, and why.
[[nodiscard]] QString not_opened(const io::LegacyPath& file,
                                 const QString& why);

/// "This run is shifted by −5 h. …": what is asked of a run
/// (view::ImportedShift).
[[nodiscard]] QString shift_question(const QLocale& locale,
                                     std::chrono::milliseconds by);

}  // namespace mov::app::import_words
