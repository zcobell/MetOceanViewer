// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <atomic>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "mov/app/import_report.hpp"
#include "mov/app/legacy_files.hpp"
#include "mov/app/read_error.hpp"
#include "mov/core/meta.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/view/legacy_import.hpp"
#include "mov/view/run_form.hpp"

class QUrl;

namespace mov::app {

class AddFileListModel;
class RangeField;
struct AddFile;
struct ImportedSession;
struct NewFile;
struct SessionEntry;

/// A session of MetOceanViewer 4, and what can be told of it at once.
struct ReadSession {
  FoundLegacySession found;
  ImportReport report;
};

/// What Add data does for the sessions of MetOceanViewer 4 and the files that
/// they name.
///
/// AddData takes each of them through its stages, as any other file, and says
/// here how it went (told_*): what a file turned out to be other than its
/// session said is told in the session's report (AddFile::imported), the one
/// place for what is not taken over.
///
/// A file that is not there, or that nobody looked for because it is on another
/// computer, is away (AddFile::away). It is looked for in another folder here,
/// and goes back when it cannot be read.
///
/// GUI thread.
class LegacySessions final : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object. The days that a session showed go to
  /// `range`.
  LegacySessions(AddFileListModel& files, RangeField& range,
                 QObject* parent = nullptr);
  LegacySessions(const LegacySessions&) = delete;
  LegacySessions& operator=(const LegacySessions&) = delete;
  LegacySessions(LegacySessions&&) = delete;
  LegacySessions& operator=(LegacySessions&&) = delete;
  /// Stops the look in a folder.
  ~LegacySessions() override;

  /// Reads the session at `path`. For a worker: it looks at the disk, and a
  /// session can have thousands of rows.
  [[nodiscard]] static std::expected<ReadSession, io::Error> read(
      const std::filesystem::path& path, const io::ReadContext& ctx);
  /// File `key` is the session `session`. Returns the files that it names, to
  /// be added.
  [[nodiscard]] std::vector<NewFile> take(std::uint64_t key,
                                          ReadSession session);

  /// File `key` was detected, was looked into, and has its layer's settings.
  /// Nothing for a file of no session.
  void told_kind(std::uint64_t key, io::FileType kind);
  void told_run(std::uint64_t key, const view::RunForm& run);
  void told_series(std::uint64_t key, const view::ImportedSeries& series,
                   std::span<const core::SeriesMeta> schema);
  /// File `key` is a layer now. With the first of a session, the days that it
  /// showed become the range.
  void told_added(std::uint64_t key);

  /// `file` ended without a layer, as its message says: if it was away, it is
  /// so again, where its session has it, with the reason.
  static void put_back(AddFile& file);

  /// Looks in `folder`, a local one, for every file that is away, by name. A
  /// look that still runs ends: this one looks for its files too.
  void look_in_folder(const QUrl& folder);

 Q_SIGNALS:
  /// File `key` was found in the folder, and waits to be opened from there.
  void fileFound(quint64 key);
  /// The look ended, for every file that still waited for it.
  void lookEnded();

 private:
  struct LookedFor {
    std::uint64_t key;
    /// AddFile::stage as the look began.
    std::uint64_t stage;
  };

  /// A file that a session names, and that session.
  struct Named {
    const AddFile& file;
    const SessionEntry& entry;
    ImportedSession& session;
  };
  /// File `key` with its session; none for a file of no session. A change of
  /// the list ends the references.
  [[nodiscard]] std::optional<Named> named(std::uint64_t key);
  void on_looked(const std::vector<LookedFor>& files,
                 const QueuedRead<std::vector<FileInFolder>>& found);
  /// Stops the look when no file waits for it any more.
  void stop_idle_look();

  AddFileListModel& files_;
  RangeField& range_;
  /// Stops the look that runs; null for none.
  std::shared_ptr<std::atomic<bool>> look_stop_ = nullptr;
};

}  // namespace mov::app
