// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/appearance.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// What AppState may pass to the view-models it builds: references into
/// AppServices, which outlives AppState. A view-model takes only the ones
/// it uses. A service joins this list when the first view-model needs it.
struct AppStateServices {
  Clock& clock;
  TimerSource& timer_source;
  /// What the startup read of the settings file found, told in a toast.
  const SettingsReport& settings_report;
  /// The user's settings: Appearance reads and writes the theme there.
  SettingsStore& settings_store;
  /// Listened to only (const): its writeFailed() becomes a toast.
  const SettingsWriter& settings_writer;
};

/// What the QML window sees (docs/gui-design.md §4.1): the root window takes
/// it as its required property `appState`. Composition only: it owns the
/// view-models and connects them to the services and to each other (the
/// settings toasts: settings_toasts.hpp); what a view-model decides is in
/// the view-model, and AppState holds no state beyond them.
/// Its owner, ui::CompositionRoot, destroys it after the QML engine and
/// before AppServices. Registered for QML by ui as the uncreatable type
/// `AppState` (src/ui/qml_types/app_types.hpp). Not final: QML's
/// registration derives from every registered object type, creatable or
/// not.
class AppState : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::Appearance* appearance READ appearance CONSTANT FINAL)
  Q_PROPERTY(mov::app::NotificationListModel* notifications READ notifications
                 CONSTANT FINAL)

 public:
  explicit AppState(AppStateServices services);
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;
  AppState(AppState&&) = delete;
  AppState& operator=(AppState&&) = delete;
  ~AppState() override;

  [[nodiscard]] Appearance* appearance() noexcept { return &appearance_; }
  [[nodiscard]] NotificationListModel* notifications() noexcept {
    return &notifications_;
  }

 private:
  Appearance appearance_;
  NotificationListModel notifications_;
};

}  // namespace mov::app
