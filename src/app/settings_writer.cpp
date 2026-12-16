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
#include <tuple>
#include <utility>

#include "mov/app/settings_file.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

SettingsWriter::SettingsWriter(SettingsStore& store, TimerSource& timers,
                               std::filesystem::path file,
                               std::chrono::milliseconds quiet, QObject* parent)
    : QObject{parent},
      store_{&store},
      file_{std::move(file)},
      quiet_{quiet},
      debounce_{timers.make_timer([this] {
        // The writer outlives its timer, and the outcome comes back to it.
        std::ignore =
            post_snapshot().result.then(this, [this](QFuture<Written> f) {
              report(providers::take_finished(f));
            });
      })},
      queue_{providers::SerialQueue::OnDestroy::drain,
             QStringLiteral("mov.settings")} {
  QObject::connect(store_, &SettingsStore::changed, this,
                   &SettingsWriter::on_changed);
}

SettingsWriter::~SettingsWriter() {
  // Teardown (docs/gui-design.md §3.4, step 2): the event loop is over.
  // A write still queued is replaced by the final snapshot; the queue's
  // destructor (OnDestroy::drain) then runs it and joins.
  debounce_->stop();
  queue_.clear();
  if (unsaved_ or unconfirmed_ > 0) {
    std::ignore = post_snapshot();
  }
}

QFuture<SettingsWriter::Written> SettingsWriter::flush() {
  debounce_->stop();
  return post_snapshot().result.then(this, [this](QFuture<Written> f) {
    Written written = providers::take_finished(f);
    report(written);
    return written;
  });
}

void SettingsWriter::on_changed() {
  unsaved_ = true;
  debounce_->start(quiet_);
}

providers::Posted<SettingsWriter::Written> SettingsWriter::post_snapshot() {
  unsaved_ = false;
  ++unconfirmed_;
  return providers::run_guarded(
      queue_, providers::SerialQueue::Priority::normal,
      [file = file_, entries = view::serialize_user_settings(
                         store_->current())](const core::StopToken& /*stop*/) {
        return write_settings_file(file, entries);
      },
      // Made here, so a write that ran out of memory reports without
      // allocating: the path is moved, not copied.
      [file = file_](fetch::Thrown thrown) mutable noexcept -> Written {
        return std::unexpected{
            SettingsWriteError{.cause = thrown, .file = std::move(file)}};
      });
}

void SettingsWriter::report(const Written& written) {
  --unconfirmed_;
  if (written) {
    return;
  }
  unsaved_ = true;  // so the quit tries once more (a full disk may clear)
  qWarning(
      "settings: a write of %s did not land",
      qUtf8Printable(QString::fromStdU16String(file_.generic_u16string())));
  if (not failure_reported_) {
    failure_reported_ = true;
    Q_EMIT writeFailed(written.error());
  }
}

}  // namespace mov::app
