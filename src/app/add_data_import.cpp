// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The part of AddData (mov/app/add_data.hpp) that is about the sessions of
// MetOceanViewer 4: the files that one names, where they are, and what of them
// is not taken over.

#include <QDir>
#include <QLocale>
#include <QString>
#include <QUrl>
#include <QtCore/QtTypes>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
#include "mov/app/import_report.hpp"
#include "mov/app/import_words.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/app/task_watch.hpp"
#include "mov/app/to_message.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/legacy_path.hpp"
#include "mov/io/legacy_session.hpp"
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
[[nodiscard]] NewFile file_of(std::uint64_t session, FoundRow found) {
  view::ImportedRow& row = found.row;
  QString path = path_text(row.file);
  return {
      .path = std::move(path),
      .seed = std::move(row.seed),
      .from_session = SessionEntry{.session = session,
                                   .file = std::move(row.file),
                                   .station_file = std::move(row.station_file),
                                   .place = found.place,
                                   .looks = std::move(row.looks),
                                   .drawn = row.drawn,
                                   .claims = row.claims}};
}

/// `file` was found in another folder, `there`: it is opened from there.
void take_found(AddFile& file, const FileInFolder& there) {
  file.path = text_of(std::get<io::OpenableFile>(*there.location).path);
  file.status = AddStatus::queued;
  if (file.seed and not file.seed->station_file) {
    file.seed->station_file = there.station_file;
  }
}

}  // namespace

void AddData::on_legacy_session(std::uint64_t key,
                                QueuedRead<ReadSession> read) {
  if (not read) {
    on_failed(key, read.error());
    return;
  }
  FoundLegacySession& found = read->found;
  files_.find(key)->imported = ImportedSession{
      .report = std::move(read->report),
      .days = found.dates.value_or(std::nullopt).transform(view::days_of)};
  // The files first: a session that ends with none under way ends its batch.
  std::vector<NewFile> files;
  files.reserve(found.rows.size());
  // A loop: a row without a file gives none, and the others are moved out.
  for (auto& row : found.rows) {
    if (row) {
      files.push_back(file_of(key, *std::move(row)));
    }
  }
  add_files(files);
  finish(key, AddStatus::imported, QString{});
}

// ---- What the session is told ----

ImportReport* AddData::legacy_report(std::uint64_t key) {
  const AddFile* const file = files_.find(key);
  AddFile* const session = file != nullptr and file->from_session
                               ? files_.find(file->from_session->session)
                               : nullptr;
  return session != nullptr and session->imported ? &session->imported->report
                                                  : nullptr;
}

void AddData::legacy_told(std::uint64_t key) {
  files_.changed(files_.find(key)->from_session->session);
}

void AddData::tell_kind(std::uint64_t key, io::FileType kind) {
  const AddFile& file = *files_.find(key);
  const view::AddRoute route = view::file_kind(kind).route;
  ImportReport* const report = legacy_report(key);
  if (report == nullptr or route == view::AddRoute::unreadable) {
    return;  // its own row says enough
  }
  const SessionEntry& entry = *file.from_session;
  bool told = false;
  if (const auto& said = entry.claims.kind; said and not said->allows(kind)) {
    told = report->warn(key, ImportReport::OfFile::kind,
                        import_words::other_kind(file.name, *said, kind));
  }
  const bool is_run = route == view::AddRoute::inspect_netcdf or
                      route == view::AddRoute::inspect_text;
  if (is_run and entry.drawn.shift == std::chrono::milliseconds{0}) {
    told = report->note(import_words::runs_moved()) or told;
  }
  if (told) {
    legacy_told(key);
  }
}

void AddData::tell_run(std::uint64_t key, const view::RunForm& run) {
  const AddFile& file = *files_.find(key);
  ImportReport* const report = legacy_report(key);
  if (report == nullptr) {
    return;
  }
  const SessionEntry& entry = *file.from_session;
  bool told = false;
  const auto own = view::own_start(run);
  if (const auto& said = entry.claims.start; own and said and *own != *said) {
    told = report->warn(key, ImportReport::OfFile::start,
                        import_words::other_start(file.name, *said, *own));
  }
  const auto* const ascii = std::get_if<view::AsciiRun>(&run.file);
  if (ascii != nullptr and not ascii->station_file and entry.station_file) {
    told = report->warn(
               key, ImportReport::OfFile::station_file,
               import_words::no_station_file(file.name, *entry.station_file)) or
           told;
  }
  if (told) {
    legacy_told(key);
  }
}

void AddData::tell_series(std::uint64_t key, const view::ImportedSeries& series,
                          std::span<const core::SeriesMeta> schema) {
  const AddFile& file = *files_.find(key);
  ImportReport* const report = legacy_report(key);
  if (report == nullptr) {
    return;
  }
  bool told = false;
  const QLocale locale;
  if (series.lost) {
    told = report->warn(
        key, ImportReport::OfFile::lost_calibration,
        import_words::lost(locale, file.name, schema, *series.lost));
  }
  if (series.near_menu) {
    told = report->warn(key, ImportReport::OfFile::near_factor,
                        import_words::near_factor(locale, file.name,
                                                  *series.near_menu)) or
           told;
  }
  if (told) {
    legacy_told(key);
  }
}

void AddData::take_days(std::uint64_t key) {
  const AddFile* const file = files_.find(key);
  AddFile* const session = file != nullptr and file->from_session
                               ? files_.find(file->from_session->session)
                               : nullptr;
  if (session == nullptr or not session->imported) {
    return;
  }
  const auto days = std::exchange(session->imported->days, std::nullopt);
  if (not days) {
    return;
  }
  const std::optional<QString> why_not = range_.choose_imported(*days);
  // Looked for again: the range's signals went out meanwhile.
  if (ImportReport* const report = legacy_report(key)) {
    if (why_not) {
      report->warn(import_words::range_stays(*days, *why_not));
    } else {
      report->note(import_words::range_is(*days));
    }
    legacy_told(key);
  }
}

// ---- Files that are not here ----

void AddData::put_back(AddFile& file, view::AddStatus away) {
  const io::LegacyPath& stored = file.from_session->file;
  file.path = path_text(stored);
  file.message = import_words::not_opened(stored, file.message);
  file.kind.reset();
  file.warnings = 0;
  file.status = away;
}

void AddData::openAnyway(quint64 file) {
  const AddFile* const wanted = files_.find(file);
  if (wanted == nullptr or wanted->status != AddStatus::elsewhere) {
    return;
  }
  selected_.choose(files_.row_of(file).value_or(-1));
  files_.find(file)->message.clear();
  detect(file);
}

void AddData::lookInFolder(const QUrl& folder) {
  if (not folder.isLocalFile()) {
    return;
  }
  const QString path = folder.toLocalFile();
  const QString name = QDir{path}.dirName();
  std::vector<LookedFor> files;
  std::vector<MissingFile> wanted;
  files_.update_each([&](AddFile& file) {
    const bool looking = file.status == AddStatus::looking;
    if (not file.from_session or not(looking or file.away())) {
      return;
    }
    SessionEntry& entry = *file.from_session;
    entry.looked_in = name;
    file.message.clear();
    file.status = AddStatus::looking;
    files.push_back({.key = file.key, .stage = ++file.stage});
    wanted.push_back({.name = entry.file.file_name,
                      .station_name = entry.station_file.transform(
                          [](const io::LegacyPath& station_file) {
                            return std::filesystem::path{
                                station_file.file_name};
                          })});
  });
  if (files.empty()) {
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
      [this, files = std::move(files)](auto future) {
        on_looked_in(files, providers::take_finished(future));
      });
}

void AddData::stop_idle_look() {
  if (folder_stop_ and
      not std::ranges::contains(files_.files(), AddStatus::looking,
                                &AddFile::status)) {
    folder_stop_->store(true);
  }
}

void AddData::on_looked_in(const std::vector<LookedFor>& files,
                           const QueuedRead<std::vector<FileInFolder>>& found) {
  // Those that nobody stopped, nor looked for in another folder since.
  std::unordered_map<std::uint64_t, std::size_t> waiting;
  for (std::size_t i = 0; i < files.size(); ++i) {
    if (is_at(files[i].key, files[i].stage)) {
      waiting.emplace(files[i].key, i);
    }
  }
  std::vector<std::uint64_t> here;
  files_.update_each([&](AddFile& file) {
    const auto place = waiting.find(file.key);
    if (place == waiting.end() or not file.from_session) {
      return;
    }
    if (not found) {
      file.message = one_line(to_message(found.error()));
      put_back(
          file,
          away_status(file.from_session->place).value_or(AddStatus::missing));
      return;
    }
    const FileInFolder& there = (*found)[place->second];
    if (there.place == FilePlace::here and there.location) {
      take_found(file, there);
      here.push_back(file.key);
      return;
    }
    SessionEntry& entry = *file.from_session;
    if (there.location) {  // a link to another computer
      entry.place = there.place;
      entry.file.location = *there.location;
    }
    put_back(file, away_status(entry.place).value_or(AddStatus::missing));
    if (not there.location) {
      file.message = import_words::not_there(entry.file, entry.looked_in);
    }
  });
  std::ranges::for_each(here, [this](std::uint64_t key) { detect(key); });
  after_end();
}

}  // namespace mov::app
