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
#include <optional>

#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// Saves the SettingsStore's settings to the settings file
/// (docs/gui-design.md §4.10), on a queue of its own (the settings queue,
/// §3.4): never on the GUI thread, one write at a time, each the whole
/// snapshot as serialize_user_settings gives it, so the last one wins.
///
/// The invariant: the file is rewritten when the current settings differ
/// from the last snapshot the file is known to hold (`confirmed`), or a
/// write's outcome has not come back. So:
/// - A change is written after `quiet` (500 ms) without another change.
/// - flush() writes now and returns whether the write landed.
/// - writeFailed() reports the first background write that did not land
///   (one toast per session). Every failed write is logged, on the queue's
///   thread, the final one included.
/// - shut_down() (teardown, after the event loop; the destructor calls it
///   if no one did) stops the debounce, drops the writes not yet started
///   (not the running one) and queues the final snapshot when the
///   invariant asks for it. The queue's destructor runs that write and
///   joins (decision 87); nothing cancels it. An untouched file (nothing
///   changed, nothing rejected) is not rewritten, so a key it has that
///   this version does not know stays.
///
/// On the GUI thread, as the store is; the store outlives the writer.
class SettingsWriter final : public QObject {
  Q_OBJECT

 public:
  using Written = std::expected<void, SettingsWriteError>;

  static constexpr std::chrono::milliseconds default_quiet{500};

  /// `confirmed`: the settings the file holds, as read at startup; nullopt
  /// when the read found something to report (SettingsReport::clean() is
  /// false), so that the quit rewrites the file.
  SettingsWriter(SettingsStore& store, TimerSource& timers,
                 std::filesystem::path file,
                 std::optional<view::UserSettings> confirmed,
                 std::chrono::milliseconds quiet = default_quiet,
                 QObject* parent = nullptr);
  SettingsWriter(const SettingsWriter&) = delete;
  SettingsWriter& operator=(const SettingsWriter&) = delete;
  SettingsWriter(SettingsWriter&&) = delete;
  SettingsWriter& operator=(SettingsWriter&&) = delete;
  ~SettingsWriter() override;

  /// Writes the current settings now (a pending debounce is dropped: this
  /// write covers it). The future finishes on the GUI thread with whether
  /// the write landed, from QSettings::status() after sync(); a failure is
  /// the caller's to show, and writeFailed() is not emitted for it. It is
  /// a GUI-thread stage on a queue task: consume it with then(context, f);
  /// cancelling it stops nothing. It finishes cancelled only if the
  /// writer is destroyed first.
  [[nodiscard]] QFuture<Written> flush();

  /// The first step of the teardown (app_services.hpp): stops the
  /// debounce, drops the queued writes and queues the final snapshot if
  /// the file needs it. Later calls, and changes after it, do nothing.
  void shut_down();

 Q_SIGNALS:
  /// The first background (debounced) write that did not land.
  void writeFailed(const mov::app::SettingsWriteError& error);

 private:
  void on_changed();
  /// The debounce fired: writes the current settings, reporting a failure.
  void on_quiet();
  /// Queues a write of the current settings.
  [[nodiscard]] providers::Posted<Written> post_snapshot();
  /// A write's outcome came back: `snapshot` is what it wrote.
  void confirm(const view::UserSettings& snapshot, const Written& written);

  SettingsStore* store_;
  std::filesystem::path file_;
  std::chrono::milliseconds quiet_;
  std::unique_ptr<Timer> debounce_;
  /// The last snapshot the file is known to hold; nullopt when unknown.
  std::optional<view::UserSettings> confirmed_;
  /// Writes queued whose outcome has not come back to this thread.
  std::size_t unconfirmed_ = 0;
  bool failure_reported_ = false;
  bool shut_down_ = false;
  /// Last: destroyed first, so its join (which runs the final write) comes
  /// before the rest of the writer goes.
  providers::SerialQueue queue_;
};

}  // namespace mov::app
