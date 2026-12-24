// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <filesystem>
#include <span>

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
[[nodiscard]] Message to_message(const view::ExportProblem& problem,
                                 const view::ExportRequest& request);

/// "D Shell Beach: still loading; not exported".
[[nodiscard]] QString skipped_line(const view::SkippedMember& member);

/// The toast an export to `file` ends in, without an origin:
/// - written: success, with a line of details for each member left out and
///   each of the writer's warnings;
/// - written, but the system did not confirm that it reached the disk
///   (io::target_replaced): a warning;
/// - cancelled: info;
/// - any other error: an error, which stays until dismissed.
[[nodiscard]] Toast export_toast(const std::filesystem::path& file,
                                 const Written& written,
                                 std::span<const view::SkippedMember> skipped);

}  // namespace mov::app
