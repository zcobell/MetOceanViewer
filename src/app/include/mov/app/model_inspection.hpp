// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <filesystem>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/view/run_answers.hpp"
#include "mov/view/run_form.hpp"

/// The inspect stage of Add data (docs/phase6-design.md section 2.3): what a
/// worker finds out of an output of ADCIRC before the user is asked anything,
/// and again as the user answers. Blocking I/O: those of a netCDF file run on
/// the netCDF queue, the others on the pool.
namespace mov::app {

/// What is known of an output before it is looked into.
struct KnownOfRun {
  /// What the form starts with (view::RunSharing::proposed).
  view::RunAnswers proposed = view::first_answers();
  std::optional<view::RunSeed> seed{};
};

/// The form of the output at `path`, an ASCII one. Its first lines are read,
/// and its station file when the seed names one.
[[nodiscard]] std::expected<view::RunForm, io::Error> inspect_ascii_run(
    const std::filesystem::path& path, const KnownOfRun& known,
    const io::ReadContext& ctx);

/// The same of a netCDF file, and where its stations are. Longitude and
/// latitude are tried first, and are the file's own answer when they fit. The
/// coordinate system that is proposed comes after them.
[[nodiscard]] std::expected<view::RunForm, io::Error> inspect_netcdf_run(
    const std::filesystem::path& path, const KnownOfRun& known,
    const io::ReadContext& ctx);

/// Where the stations of the output at `path` are, if `question` is right.
/// `first` is the first station of a netCDF file, as written, from its outline.
/// A question that is not right gets an answer that says why; the only error is
/// io::Cancelled.
[[nodiscard]] std::expected<view::PlaceAnswer, io::Error> find_places(
    const std::filesystem::path& path, const view::PlaceQuestion& question,
    std::optional<core::Xy> first, const io::ReadContext& ctx);

}  // namespace mov::app
