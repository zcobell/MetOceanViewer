// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/first_run.hpp"

#include <QObject>

#include "mov/app/settings_store.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

[[nodiscard]] bool card_shown(const view::UserSettings& settings) noexcept {
  return not settings.remembered.first_run_dismissed;
}

}  // namespace

FirstRun::FirstRun(SettingsStore& settings, QObject* parent)
    : QObject{parent},
      settings_{&settings},
      shown_{card_shown(settings.current())},
      update_check_on_{settings.current().preferences.updates_enabled} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &FirstRun::on_settings_changed);
}

FirstRun::~FirstRun() = default;

void FirstRun::dismiss() {
  settings_->update([](view::UserSettings& settings) {
    settings.remembered.first_run_dismissed = true;
  });
}

void FirstRun::on_settings_changed() {
  const view::UserSettings& current = settings_->current();
  const bool shown = card_shown(current);
  const bool update_check_on = current.preferences.updates_enabled;
  const bool shown_changed = shown != shown_;
  const bool update_check_changed = update_check_on != update_check_on_;
  shown_ = shown;
  update_check_on_ = update_check_on;
  if (shown_changed) {
    Q_EMIT shownChanged();
  }
  if (update_check_changed) {
    Q_EMIT updateCheckOnChanged();
  }
}

}  // namespace mov::app
