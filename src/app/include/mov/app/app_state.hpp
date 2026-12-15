// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

namespace mov::app {

/// What the QML window sees: the root window takes it as its required
/// property `appState`, and each panel the view-models it uses
/// (docs/gui-design.md §4.1, S2). Composition only: it owns the view-models
/// and holds no logic, no state of its own and no reference to AppServices.
/// It is destroyed after the QML engine and before AppServices. Registered
/// for QML by ui as the uncreatable type `AppState`
/// (src/ui/qml_types/app_types.hpp). Not final: QML's registration derives
/// from every registered object type, creatable or not.
class AppState : public QObject {
  Q_OBJECT

 public:
  AppState();
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;
  AppState(AppState&&) = delete;
  AppState& operator=(AppState&&) = delete;
  ~AppState() override;
};

}  // namespace mov::app
