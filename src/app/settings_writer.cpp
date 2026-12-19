// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_writer.hpp"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QtCore/QtGlobal>
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <tuple>
#include <utility>

#include "mov/app/settings_file.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

/// Writes `entries` into `file`, logging a failure: on the queue's thread,
/// so the final write's failure, which no continuation sees, is logged too.
[[nodiscard]] SettingsWriter::Written write_logged(
    const std::filesystem::path& file, const view::SettingsEntries& entries) {
  SettingsWriter::Written written = write_settings_file(file, entries);
  if (not written) {
    qWarning(
        "settings: a write of %s did not land",
        qUtf8Printable(QString::fromStdU16String(file.generic_u16string())));
  }
  return written;
}

}  // namespace

SettingsWriter::SettingsWriter(SettingsStore& store, TimerSource& timers,
                               std::filesystem::path file,
                               std::optional<view::UserSettings> confirmed,
                               std::chrono::milliseconds quiet, QObject* parent)
    : QObject{parent},
      store_{&store},
      file_{std::move(file)},
      quiet_{quiet},
      debounce_{timers.make_timer([this] { on_quiet(); })},
      confirmed_{std::move(confirmed)},
      queue_{providers::SerialQueue::OnDestroy::drain,
             QStringLiteral("mov.settings")} {
  QObject::connect(store_, &SettingsStore::changed, this,
                   &SettingsWriter::on_changed);
}

// shut_down serializes the settings and posts the last write, which
// allocates: an allocation failure at shutdown ends the process, which is
// acceptable there (nothing is left to save it for).
// NOLINTNEXTLINE(bugprone-exception-escape)
SettingsWriter::~SettingsWriter() { shut_down(); }

void SettingsWriter::shut_down() {
  if (shut_down_) {
    return;
  }
  shut_down_ = true;
  debounce_->stop();
  queue_.clear();  // a cleared write's outcome never comes back
  if (confirmed_ != store_->current() or unconfirmed_ > 0) {
    std::ignore = post_snapshot();
  }
}

QFuture<SettingsWriter::Written> SettingsWriter::flush() {
  debounce_->stop();
  return post_snapshot().result.then(
      this, [this, snapshot = store_->current()](QFuture<Written> f) {
        Written written = providers::take_finished(f);
        confirm(snapshot, written);
        return written;
      });
}

void SettingsWriter::on_changed() {
  if (not shut_down_) {
    debounce_->start(quiet_);
  }
}

void SettingsWriter::on_quiet() {
  // The writer outlives its timer, and the outcome comes back to it.
  std::ignore = post_snapshot().result.then(
      this, [this, snapshot = store_->current()](QFuture<Written> f) {
        const Written written = providers::take_finished(f);
        confirm(snapshot, written);
        if (not written and not failure_reported_) {
          failure_reported_ = true;
          Q_EMIT writeFailed(written.error());
        }
      });
}

providers::Posted<SettingsWriter::Written> SettingsWriter::post_snapshot() {
  ++unconfirmed_;
  return providers::run_guarded(
      queue_, providers::SerialQueue::Priority::normal,
      [file = file_, entries = view::serialize_user_settings(
                         store_->current())](const core::StopToken& /*stop*/) {
        return write_logged(file, entries);
      },
      // Made here, so a write that ran out of memory reports without
      // allocating: the path is moved, not copied. (A throw is not
      // logged: logging allocates.)
      [file = file_](fetch::Thrown thrown) mutable noexcept -> Written {
        return std::unexpected{
            SettingsWriteError{.cause = thrown, .file = std::move(file)}};
      });
}

void SettingsWriter::confirm(const view::UserSettings& snapshot,
                             const Written& written) {
  // Outcomes come back in the order the writes ran (one queue), so a
  // landed write's snapshot is what the file holds now.
  --unconfirmed_;
  if (written) {
    confirmed_ = snapshot;
  }
}

}  // namespace mov::app
