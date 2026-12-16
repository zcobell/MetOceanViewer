// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

#include <QObject>
#include <algorithm>
#include <optional>
#include <utility>

#include "mov/app/message.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

std::optional<Toast> settings_read_toast(const SettingsRead& read) {
  if (read.error) {
    return Toast{.kind = Toast::Kind::warning,
                 .message = to_message(*read.error),
                 .actions = {}};
  }
  if (std::ranges::none_of(read.parsed.problems, view::worth_telling)) {
    return std::nullopt;
  }
  return Toast{.kind = Toast::Kind::warning,
               .message = to_message(read.parsed.problems),
               .actions = {}};
}

AppState::AppState(AppStateServices services)
    : notifications_{services.timer_source} {
  if (auto toast = settings_read_toast(services.settings_read)) {
    notifications_.post(*std::move(toast));
  }
  QObject::connect(&services.settings_writer, &SettingsWriter::writeFailed,
                   &notifications_, [this](const SettingsWriteError& error) {
                     notifications_.post(Toast{.kind = Toast::Kind::error,
                                               .message = to_message(error),
                                               .actions = {}});
                   });
}

AppState::~AppState() = default;

}  // namespace mov::app
