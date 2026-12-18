// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

#include <QObject>
#include <utility>

#include "mov/app/settings_file.hpp"
#include "mov/app/settings_toasts.hpp"
#include "mov/app/settings_writer.hpp"

namespace mov::app {

AppState::AppState(AppStateServices services)
    : appearance_{services.settings_store},
      notifications_{services.timer_source} {
  if (auto toast = settings_report_toast(services.settings_report)) {
    notifications_.post(*std::move(toast));
  }
  QObject::connect(&services.settings_writer, &SettingsWriter::writeFailed,
                   &notifications_, [this](const SettingsWriteError& error) {
                     notifications_.post(settings_write_toast(error));
                   });
}

AppState::~AppState() = default;

}  // namespace mov::app
