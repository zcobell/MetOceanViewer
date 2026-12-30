// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <QStringList>
#include <chrono>
#include <optional>
#include <span>
#include <string>

#include "mov/app/legacy_files.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/view/legacy_import.hpp"

/// The import of a session of MetOceanViewer 4 in words, a line each.
namespace mov::app::import_words {

/// What a session has that the layers of its files will not, or not as it was.
struct Report {
  /// What the user has to see: something of a layer is lost.
  QStringList warnings;
  /// What is so for nearly every session. It opens no dialog.
  QStringList notes;
};
[[nodiscard]] Report report(const FoundSession& session);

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

/// Where the session has a file that is not here, for the file's row.
[[nodiscard]] QString not_here(const io::LegacyPath& file);

/// "This run is shifted by −5 h. …": what is asked of a run
/// (view::ImportedShift).
[[nodiscard]] QString shift_question(const QLocale& locale,
                                     std::chrono::milliseconds by);

}  // namespace mov::app::import_words
