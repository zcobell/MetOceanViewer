// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// What AppState may pass to the view-models it builds: references into
/// AppServices, which outlives AppState. A view-model takes only the ones
/// it uses. A service joins this list when the first view-model needs it.
struct AppStateServices {
  Clock& clock;
  TimerSource& timer_source;
};

/// What the QML window sees (docs/gui-design.md §4.1): the root window takes
/// it as its required property `appState`. Composition only: it will own
/// the view-models and holds no logic and no state of its own. Its owner,
/// ui::CompositionRoot, destroys it after the QML engine and before
/// AppServices. Registered for QML by ui as the uncreatable type `AppState`
/// (src/ui/qml_types/app_types.hpp). Not final: QML's registration derives
/// from every registered object type, creatable or not.
class AppState : public QObject {
  Q_OBJECT

 public:
  explicit AppState(AppStateServices services);
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;
  AppState(AppState&&) = delete;
  AppState& operator=(AppState&&) = delete;
  ~AppState() override;
};

}  // namespace mov::app
