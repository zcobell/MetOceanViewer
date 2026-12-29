// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <filesystem>
#include <span>

#include "mov/app/export_source.hpp"
#include "mov/app/message.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/view/export.hpp"

/// What the user reads about an export (docs/chart-design.md §6.4). Names from
/// outside (a station's, a file's) go through fetch::printable, as every
/// Message's do (to_message.hpp).
namespace mov::app {

/// Why `request` has no plan. The body is a sentence or two, for a dialog's
/// refused format; the details list the compare members that give nothing.
/// `stations` are the ones asked about: each is called by its name, as the
/// headers do, and by its id when it has none or shares it with another, or
/// when it is not among them.
[[nodiscard]] Message to_message(
    const view::ExportProblem& problem, const view::ExportRequest& request,
    std::span<const view::NamedStation> stations = {});

/// The same of a scope that has nothing now: "The station's data are still
/// loading."
[[nodiscard]] QString no_snapshot(const NoSnapshot& why);

/// Of a file that is written: "D Shell Beach: still loading; not exported".
[[nodiscard]] QString skipped_line(const view::SkippedMember& member);
/// Of a file to be: "D Shell Beach: still loading" for each member left out,
/// then "B Pensacola: no data in the visible window" for each that an image
/// names without a line.
[[nodiscard]] QStringList left_out_lines(const view::MemberNotes& notes);
/// "Predicted, not observed: A Pensacola, C Shell Beach"; empty without one.
[[nodiscard]] QString stand_ins_line(const view::MemberNotes& notes);
/// Of a file to be: "Wind speed: computed from its components" for each series
/// that it does not have for that.
[[nodiscard]] QStringList computed_lines(const view::MemberNotes& notes);
/// Of a file to be, and of one written: "Water level: raised 0.12 m; datum MSL
/// stated by the user" for each series that the user changed, a member's with
/// the station first.
[[nodiscard]] QStringList altered_lines(const view::MemberNotes& notes);
/// In an image: "Not shown: D Shell Beach (still loading)".
[[nodiscard]] QString not_shown_line(const view::SkippedMember& member);

/// The toasts of an export under way, without an origin: while it is saved,
/// and once it was told to stop. They have no progress, which the writers do
/// not report.
[[nodiscard]] Toast exporting_toast();
[[nodiscard]] Toast cancelling_toast();

/// The toast an export to `file` ends in, without an origin:
/// - written: success, with a line of details for each member left out, for
///   the stand-ins, for each member out of an image's window, for each
///   computed series left out, for each series that the user changed and for
///   each of the writer's warnings;
/// - written, but the system did not confirm that it reached the disk
///   (io::FileWritten::not_durable): the same as a warning that says so;
/// - cancelled: info;
/// - any other error, an image's own included: an error, which stays until
///   dismissed.
[[nodiscard]] Toast export_toast(const std::filesystem::path& file,
                                 const Exported& written,
                                 const view::MemberNotes& notes);

/// The error toast of a save dialog that named no file of this computer.
[[nodiscard]] Toast not_a_file_toast();
/// The error toast of a file accepted for an export nobody proposed.
[[nodiscard]] Toast no_proposal_toast();

}  // namespace mov::app
