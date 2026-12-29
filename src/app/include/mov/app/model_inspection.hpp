// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <filesystem>

#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/view/run_form.hpp"

/// The inspect stage of Add data (docs/phase6-design.md section 2.3): what a
/// worker finds out of an output of ADCIRC before the user is asked anything,
/// and again as the user answers. Blocking I/O: those of a netCDF file run on
/// the netCDF queue, the others on the pool.
namespace mov::app {

/// The form of the output at `path`, an ASCII one, with the answers given last.
/// Its first lines are read.
[[nodiscard]] std::expected<view::RunForm, io::Error> inspect_ascii_run(
    const std::filesystem::path& path, const view::RunAnswers& answers,
    const io::ReadContext& ctx);

/// The same of a netCDF file, and where its stations are. A file whose stations
/// cannot be in the coordinate system of the last answers is tried in
/// longitude and latitude.
[[nodiscard]] std::expected<view::RunForm, io::Error> inspect_netcdf_run(
    const std::filesystem::path& path, const view::RunAnswers& answers,
    const io::ReadContext& ctx);

/// Where the stations of the output at `path` are, if `question` is right. A
/// question that is not gets an answer that says why; the only error is
/// io::Cancelled.
[[nodiscard]] std::expected<view::PlaceAnswer, io::Error> find_places(
    const std::filesystem::path& path, const view::PlaceQuestion& question,
    const io::ReadContext& ctx);

}  // namespace mov::app
