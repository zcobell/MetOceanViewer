// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/legacy_files.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/io/error.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/legacy_import.hpp"

namespace mov::app {

namespace {

namespace fs = std::filesystem;

struct PlacedFile {
  FilePlace place;
  io::LegacyLocation location;
};

/// How far the parts of a path are there without a link among them.
struct Walk {
  /// Up to the first that is a link or is not there; else the whole path.
  fs::path at;
  fs::file_type type;
  /// What comes after `at`.
  fs::path rest{};
};

/// Asks of each part of `file` what it is. The system never follows a link
/// here, so it opens nothing on another computer. The parts that `folder` has
/// too are not asked: the user went there.
[[nodiscard]] Walk walk(const fs::path& folder, const fs::path& file) {
  const auto shared = std::ranges::distance(
      file.begin(), std::ranges::mismatch(file, folder).in1);
  const fs::path root = file.root_path();
  const auto known =
      std::max(shared, std::ranges::distance(root.begin(), root.end()));
  const auto unknown = std::ranges::next(file.begin(), known, file.end());
  const auto join = [](const fs::path& path, const fs::path& part) {
    return path / part;
  };
  Walk out{
      .at = std::ranges::fold_left(file.begin(), unknown, fs::path{}, join),
      .type = fs::file_type::directory};
  // A loop: it ends at the first part that is a link or not there.
  for (auto part = unknown; part != file.end(); ++part) {
    std::error_code error;
    out.at /= *part;
    out.type = fs::symlink_status(out.at, error).type();
    if (out.type == fs::file_type::symlink or
        out.type == fs::file_type::not_found or
        out.type == fs::file_type::none) {
      out.rest =
          std::ranges::fold_left(std::next(part), file.end(), fs::path{}, join);
      break;
    }
  }
  return out;
}

/// `rest` below `folder`; not `folder / rest`, which ends in a slash when there
/// is no rest.
[[nodiscard]] fs::path below(const fs::path& folder, const fs::path& rest) {
  return rest.empty() ? folder : folder / rest;
}

/// Where the link `link` leads, by the text that it holds.
[[nodiscard]] io::LegacyLocation target_of(const fs::path& link) {
  std::error_code error;
  const std::u8string text = fs::read_symlink(link, error).u8string();
  return io::link_target(std::string{text.begin(), text.end()},
                         link.parent_path());
}

/// Looks for `file`, which a session in `folder` names or the user looks for
/// there. A link to another computer is where the look ends, as with a path to
/// one; any other is followed.
[[nodiscard]] PlacedFile look_for(const fs::path& folder,
                                  const fs::path& file) {
  constexpr int most_links = 40;  // as Linux; links can go round
  const auto not_found = [&file] {
    return PlacedFile{.place = FilePlace::not_found,
                      .location = io::OpenableFile{file}};
  };
  fs::path now = file;
  // A loop: each turn follows a link, or is the last.
  for (int links = 0; links <= most_links; ++links) {
    const Walk seen = walk(folder, now);
    if (seen.type == fs::file_type::regular and seen.rest.empty()) {
      return {.place = FilePlace::here, .location = io::OpenableFile{seen.at}};
    }
    if (seen.type != fs::file_type::symlink) {
      return not_found();  // nothing there, or a folder or a device
    }
    io::LegacyLocation to = target_of(seen.at);
    if (auto* const network = std::get_if<io::NetworkFile>(&to)) {
      network->path = below(network->path, seen.rest);
      return {.place = FilePlace::elsewhere, .location = std::move(to)};
    }
    auto* const openable = std::get_if<io::OpenableFile>(&to);
    if (openable == nullptr) {
      return not_found();
    }
    now = below(openable->path, seen.rest);
  }
  return not_found();
}

[[nodiscard]] PlacedFile placed(const fs::path& folder,
                                const io::LegacyLocation& location) {
  return std::visit(
      core::Overloaded{[&](const io::OpenableFile& file) {
                         return look_for(folder, file.path);
                       },
                       [&](const io::NetworkFile&) {
                         return PlacedFile{.place = FilePlace::elsewhere,
                                           .location = location};
                       },
                       [&](const io::ForeignFile&) {
                         return PlacedFile{.place = FilePlace::not_found,
                                           .location = location};
                       }},
      location);
}

/// Where the file is that `found` says is here; none for any other.
[[nodiscard]] std::optional<fs::path> path_here(const PlacedFile& found) {
  return found.place == FilePlace::here
             ? std::optional{std::get<io::OpenableFile>(found.location).path}
             : std::nullopt;
}

/// `row` of a session in `folder`, its files looked for.
[[nodiscard]] FoundRow found(const fs::path& folder, io::LegacyRow row) {
  view::ImportedRow made = view::import_row(std::move(row));
  if (made.station_file) {
    PlacedFile station = placed(folder, made.station_file->location);
    made.seed.station_file = path_here(station);
    made.station_file->location = std::move(station.location);
  }
  PlacedFile file = placed(folder, made.file.location);
  made.file.location = std::move(file.location);
  return {.row = std::move(made), .place = file.place};
}

}  // namespace

std::optional<view::AddStatus> away_status(FilePlace place) {
  switch (place) {
    case FilePlace::here:
      break;
    case FilePlace::not_found:
      return view::AddStatus::missing;
    case FilePlace::elsewhere:
      return view::AddStatus::elsewhere;
  }
  return std::nullopt;
}

std::expected<FoundLegacySession, io::Error> find_legacy_session(
    const std::filesystem::path& path, const io::ReadContext& ctx) {
  auto read = io::read_legacy_session(path, ctx);
  if (not read) {
    return std::unexpected{std::move(read).error()};
  }
  FoundLegacySession out{.rows = {},
                         .dates = std::move(read->value.dates),
                         .not_imported = read->value.not_imported,
                         .warnings = std::move(read->warnings)};
  out.rows.reserve(read->value.rows.size());
  const fs::path folder = path.parent_path();
  // A loop: it ends when the task is stopped, for a disk can take its time.
  for (auto& row : read->value.rows) {
    if (ctx.stop.stop_requested()) {
      return std::unexpected{io::Error{io::Cancelled{}}};
    }
    out.rows.push_back(std::move(row).transform(
        [&](io::LegacyRow named) { return found(folder, std::move(named)); }));
  }
  return out;
}

std::expected<std::vector<FileInFolder>, io::Error> look_in(
    const std::filesystem::path& folder, const std::vector<MissingFile>& files,
    const io::ReadContext& ctx) {
  const auto in_folder = [&folder](const std::filesystem::path& name) {
    return look_for(folder, folder / name);
  };
  std::vector<FileInFolder> out;
  out.reserve(files.size());
  // A loop: it ends when the task is stopped.
  for (const MissingFile& file : files) {
    if (ctx.stop.stop_requested()) {
      return std::unexpected{io::Error{io::Cancelled{}}};
    }
    PlacedFile there = in_folder(file.name);
    const bool found = there.place != FilePlace::not_found;
    out.push_back(
        {.place = there.place,
         .location =
             found ? std::optional{std::move(there.location)} : std::nullopt,
         .station_file =
             file.station_name.transform(in_folder).and_then(path_here)});
  }
  return out;
}

}  // namespace mov::app
