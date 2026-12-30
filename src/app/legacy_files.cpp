// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/legacy_files.hpp"

#include <expected>
#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/io/error.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read.hpp"
#include "mov/view/legacy_import.hpp"

namespace mov::app {

namespace {

/// A name of a device or of a folder is no file, whatever is there.
[[nodiscard]] bool is_file(const std::filesystem::path& path) {
  std::error_code error;
  return std::filesystem::is_regular_file(path, error);
}

[[nodiscard]] FilePlace place_of(const io::LegacyLocation& location) {
  return std::visit(
      core::Overloaded{
          [](const io::OpenableFile& file) {
            return is_file(file.path) ? FilePlace::here : FilePlace::not_found;
          },
          [](const io::NetworkFile&) { return FilePlace::elsewhere; },
          [](const io::ForeignFile&) { return FilePlace::not_found; }},
      location);
}

[[nodiscard]] FoundRow found(io::LegacyRow row) {
  view::ImportedRow made = view::import_row(std::move(row));
  // import_row names one that is elsewhere to nobody.
  if (made.seed.station_file and not is_file(*made.seed.station_file)) {
    made.seed.station_file.reset();
  }
  const FilePlace place = place_of(made.file.location);
  return {.row = std::move(made), .place = place};
}

}  // namespace

std::expected<FoundSession, io::Error> find_session(
    const std::filesystem::path& path, const io::ReadContext& ctx) {
  auto read = io::read_legacy_session(path, ctx);
  if (not read) {
    return std::unexpected{std::move(read).error()};
  }
  FoundSession out{.rows = {},
                   .dates = std::move(read->value.dates),
                   .not_imported = read->value.not_imported,
                   .warnings = std::move(read->warnings)};
  out.rows.reserve(read->value.rows.size());
  // A loop: it ends when the task is stopped, for a disk can take its time.
  for (auto& row : read->value.rows) {
    if (ctx.stop.stop_requested()) {
      return std::unexpected{io::Error{io::Cancelled{}}};
    }
    out.rows.push_back(std::move(row).transform(found));
  }
  return out;
}

std::expected<std::vector<FileInFolder>, io::Error> look_in(
    const std::filesystem::path& folder, const std::vector<MissingFile>& files,
    const io::ReadContext& ctx) {
  const auto in_folder = [&folder](const std::filesystem::path& name) {
    auto path = folder / name;
    return is_file(path) ? std::optional{std::move(path)} : std::nullopt;
  };
  std::vector<FileInFolder> out;
  out.reserve(files.size());
  // A loop: it ends when the task is stopped.
  for (const MissingFile& file : files) {
    if (ctx.stop.stop_requested()) {
      return std::unexpected{io::Error{io::Cancelled{}}};
    }
    out.push_back({.path = in_folder(file.name),
                   .station_file = file.station_name.and_then(in_folder)});
  }
  return out;
}

}  // namespace mov::app
