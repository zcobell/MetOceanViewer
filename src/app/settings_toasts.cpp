// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/settings_toasts.hpp"

#include <optional>
#include <utility>

#include "mov/app/message.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

namespace {

[[nodiscard]] Toast toast(Toast::Kind kind, Message message) {
  return Toast{.kind = kind, .message = std::move(message), .origin = {}};
}

}  // namespace

std::optional<Toast> settings_report_toast(const SettingsReport& report) {
  if (report.error) {
    return toast(Toast::Kind::warning, to_message(*report.error));
  }
  return to_message(report.rejected).transform([](Message message) {
    return toast(Toast::Kind::warning, std::move(message));
  });
}

Toast settings_write_toast(const SettingsWriteError& error) {
  return toast(Toast::Kind::error, to_message(error));
}

}  // namespace mov::app
