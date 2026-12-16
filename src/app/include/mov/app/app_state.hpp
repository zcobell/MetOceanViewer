// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <optional>

#include "mov/app/clock.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"

namespace mov::app {

/// What AppState may pass to the view-models it builds: references into
/// AppServices, which outlives AppState. A view-model takes only the ones
/// it uses. A service joins this list when the first view-model needs it.
struct AppStateServices {
  Clock& clock;
  TimerSource& timer_source;
  /// For the toast that reports a settings file read with problems.
  const SettingsRead& settings_read;
  /// For the toast that reports a failed settings write.
  SettingsWriter& settings_writer;
};

/// The toast that tells the user about the settings file read at startup:
/// one for an unreadable file, else one for the stored values that were
/// not used (view::worth_telling); none when there is nothing to tell.
[[nodiscard]] std::optional<Toast> settings_read_toast(
    const SettingsRead& read);

/// What the QML window sees (docs/gui-design.md §4.1): the root window takes
/// it as its required property `appState`. Composition only: it owns the
/// view-models and wires them, and holds no logic and no state of its own.
/// Its owner, ui::CompositionRoot, destroys it after the QML engine and
/// before AppServices. Registered for QML by ui as the uncreatable type
/// `AppState` (src/ui/qml_types/app_types.hpp). Not final: QML's
/// registration derives from every registered object type, creatable or
/// not.
class AppState : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::NotificationListModel* notifications READ notifications
                 CONSTANT FINAL)

 public:
  explicit AppState(AppStateServices services);
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;
  AppState(AppState&&) = delete;
  AppState& operator=(AppState&&) = delete;
  ~AppState() override;

  [[nodiscard]] NotificationListModel* notifications() noexcept {
    return &notifications_;
  }

 private:
  NotificationListModel notifications_;
};

}  // namespace mov::app
