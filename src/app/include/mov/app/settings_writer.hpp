// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QObject>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>

#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/serial_queue.hpp"

namespace mov::app {

/// Saves the SettingsStore's settings to the settings file
/// (docs/gui-design.md §4.10), on a queue of its own (the settings queue,
/// §3.4): never on the GUI thread, one write at a time, each the whole
/// snapshot as serialize_user_settings gives it, so the last one wins.
///
/// - A change is written after `quiet` (500 ms) without another change.
/// - flush() writes now and says whether the write landed.
/// - writeFailed() reports the first failed write (one toast per session);
///   later failures are logged only.
/// - Destruction (teardown, after the event loop): stops the debounce,
///   drops the writes not yet started (not the running one), queues the
///   final snapshot if anything may be unsaved, and waits for the queue,
///   which runs it (decision 87). Nothing cancels the final write. When
///   nothing changed since the file was read, it is not written at all, so
///   a value this version rejects (a newer version's) stays in the file.
///
/// On the GUI thread, as the store is; the store outlives the writer.
class SettingsWriter final : public QObject {
  Q_OBJECT

 public:
  using Written = std::expected<void, SettingsWriteError>;

  static constexpr std::chrono::milliseconds default_quiet{500};

  SettingsWriter(SettingsStore& store, TimerSource& timers,
                 std::filesystem::path file,
                 std::chrono::milliseconds quiet = default_quiet,
                 QObject* parent = nullptr);
  SettingsWriter(const SettingsWriter&) = delete;
  SettingsWriter& operator=(const SettingsWriter&) = delete;
  SettingsWriter(SettingsWriter&&) = delete;
  SettingsWriter& operator=(SettingsWriter&&) = delete;
  ~SettingsWriter() override;

  /// Writes the current settings now (a pending debounce is dropped: this
  /// write covers it). The future finishes on the GUI thread with whether
  /// the write landed, from QSettings::status() after sync(). It is a
  /// GUI-thread stage on a queue task: consume it with then(context, f);
  /// cancelling it stops nothing. It finishes cancelled only if the
  /// writer is destroyed first.
  [[nodiscard]] QFuture<Written> flush();

 Q_SIGNALS:
  /// The first write that did not land.
  void writeFailed(const mov::app::SettingsWriteError& error);

 private:
  void on_changed();
  /// Queues a write of the current settings.
  [[nodiscard]] providers::Posted<Written> post_snapshot();
  void report(const Written& written);

  SettingsStore* store_;
  std::filesystem::path file_;
  std::chrono::milliseconds quiet_;
  std::unique_ptr<Timer> debounce_;
  /// A change not yet handed to the queue, or a write that failed.
  bool unsaved_ = false;
  /// Writes queued whose outcome has not come back to this thread.
  std::size_t unconfirmed_ = 0;
  bool failure_reported_ = false;
  /// Last: destroyed first, so its join (which runs the final write) comes
  /// before the rest of the writer goes.
  providers::SerialQueue queue_;
};

}  // namespace mov::app
