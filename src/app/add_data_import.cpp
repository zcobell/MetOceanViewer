// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The part of AddData (mov/app/add_data.hpp) that is about the sessions of
// MetOceanViewer 4: the files that one names, where they are, and what of them
// is not taken over.

#include <QDir>
#include <QLatin1Char>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/task_watch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/read.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app {

namespace {

using view::AddStatus;

[[nodiscard]] QString text_of(const std::filesystem::path& path) {
  return QString::fromStdU16String(path.u16string());
}

/// Its file, as the disk knows it; empty for one that no disk here can have.
[[nodiscard]] QString path_text(const io::LegacyPath& file) {
  if (const auto* const here = std::get_if<io::OpenableFile>(&file.location)) {
    return text_of(here->path);
  }
  const auto* const network = std::get_if<io::NetworkFile>(&file.location);
  return network != nullptr ? text_of(network->path) : QString{};
}

/// `found`, a row of the session `session`, for the list.
[[nodiscard]] NewFile file_of(std::uint64_t session, const FoundRow& found) {
  return {.path = path_text(found.row.file),
          .seed = found.row.seed,
          .listed = ListedFile{.session = session,
                               .file = found.row.file,
                               .station_file = found.row.station_file,
                               .layer = found.row.layer,
                               .place = found.place}};
}

}  // namespace

void AddData::on_session(std::uint64_t key, QueuedRead<FoundSession> found) {
  if (not found) {
    on_failed(key, found.error());
    return;
  }
  const import_words::Report told = import_words::report(*found);
  // The files first: a session that ends with none under way ends its batch.
  add_files(core::to_vector(
      found->rows |
      std::views::filter([](const auto& row) { return row.has_value(); }) |
      std::views::transform(
          [key](const auto& row) { return file_of(key, *row); })));
  if (found->dates and *found->dates) {
    Q_EMIT rangeImported(
        std::get<core::Between>(view::range_of(**found->dates)).range);
  }
  finish(key, AddStatus::imported,
         (told.warnings + told.notes).join(QLatin1Char{'\n'}),
         static_cast<std::size_t>(told.warnings.size()));
}

// ---- What the session is told ----

void AddData::tell_session(std::uint64_t key, const QString& line, Told as) {
  const AddFile* const file = files_.find(key);
  if (file == nullptr or not file->listed) {
    return;
  }
  AddFile* const session = files_.find(file->listed->session);
  if (session == nullptr or
      session->message.split(QLatin1Char{'\n'}).contains(line)) {
    return;
  }
  if (not session->message.isEmpty()) {
    session->message += QLatin1Char{'\n'};
  }
  session->message += line;
  if (as == Told::warning) {
    ++session->warnings;
  }
  files_.changed(session->key);
}

void AddData::tell_kind(std::uint64_t key, io::FileType kind) {
  const AddFile& file = *files_.find(key);
  const view::AddRoute route = view::file_kind(kind).route;
  if (not file.listed or route == view::AddRoute::unreadable) {
    return;  // its own row says enough
  }
  const view::ImportedLayer& layer = file.listed->layer;
  const bool is_run = route == view::AddRoute::inspect_netcdf or
                      route == view::AddRoute::inspect_text;
  const bool moved = is_run and layer.shift == std::chrono::milliseconds{0};
  if (layer.kind and not layer.kind->allows(kind)) {
    tell_session(key, import_words::other_kind(file.name, *layer.kind, kind),
                 Told::warning);
  }
  if (moved) {
    tell_session(key, import_words::runs_moved(), Told::note);
  }
}

void AddData::tell_run(std::uint64_t key, const view::RunForm& run) {
  const AddFile& file = *files_.find(key);
  if (not file.listed) {
    return;
  }
  const ListedFile listed = *file.listed;
  const QString name = file.name;
  const auto own = view::own_start(run);
  if (own and listed.layer.start and *own != *listed.layer.start) {
    tell_session(key,
                 import_words::other_start(name, *listed.layer.start, *own),
                 Told::warning);
  }
  const auto* const ascii = std::get_if<view::AsciiRun>(&run.file);
  if (ascii != nullptr and not ascii->station_file and listed.station_file) {
    tell_session(key, import_words::no_station_file(name, *listed.station_file),
                 Told::warning);
  }
}

// ---- Files that are not here ----

void AddData::openAnyway(int row) {
  if (row < 0 or row >= files_.rowCount({})) {
    return;
  }
  const AddFile& file = files_.files()[static_cast<std::size_t>(row)];
  if (file.status != AddStatus::elsewhere) {
    return;
  }
  const std::uint64_t key = file.key;
  files_.find(key)->message.clear();
  detect(key);
}

void AddData::lookInFolder(const QUrl& folder) {
  if (not folder.isLocalFile()) {
    return;
  }
  const QString path = folder.toLocalFile();
  const QString name = QDir{path}.dirName();
  const auto away =
      core::to_vector(files_.files() | std::views::filter(&AddFile::away) |
                      std::views::transform(&AddFile::key));
  auto wanted = core::to_vector(
      files_.files() | std::views::filter(&AddFile::away) |
      std::views::transform([](const AddFile& file) {
        return MissingFile{
            .name = file.listed->file.file_name,
            .station_name = file.listed->station_file.transform(
                [](const io::LegacyPath& station_file) {
                  return std::filesystem::path{station_file.file_name};
                })};
      }));
  if (away.empty()) {
    return;
  }
  if (folder_stop_) {
    folder_stop_->store(true);
  }
  folder_stop_ = std::make_shared<std::atomic<bool>>(false);
  watch(
      *this,
      start_on_global_pool(
          [at = std::filesystem::path{path.toStdU16String()},
           wanted = std::move(wanted)](const io::ReadContext& ctx) {
            return look_in(at, wanted, ctx);
          },
          folder_stop_),
      [] {},
      [this, away, name, stop = folder_stop_](auto future) {
        if (stop != folder_stop_) {
          return;  // another folder was chosen since
        }
        if (const auto found = providers::take_finished(future)) {
          on_looked_in(away, name, *found);
        }
      });
}

void AddData::on_looked_in(const std::vector<std::uint64_t>& keys,
                           const QString& name,
                           const std::vector<FileInFolder>& found) {
  // A loop: two lists side by side, and a signal can change the files.
  for (std::size_t i = 0; i < keys.size(); ++i) {
    AddFile* const file = files_.find(keys[i]);
    if (file == nullptr or not file->away() or not file->listed) {
      continue;
    }
    const io::LegacyPath& stored = file->listed->file;
    const auto& [path, station_file] = found[i];
    if (not path) {
      file->message = QStringLiteral("%1\nIt is not in “%2” either.")
                          .arg(import_words::not_here(stored), name);
      files_.changed(keys[i]);
      continue;
    }
    file->path = text_of(*path);
    file->message.clear();
    if (auto& seed = file->seed; seed and not seed->station_file) {
      seed->station_file = station_file;
    }
    detect(keys[i]);
  }
}

}  // namespace mov::app
