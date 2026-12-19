// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/settings_store.hpp"

namespace mov::app {

/// Whether the side panel, the drawer on the rail's current tab, is open
/// (decision 104): remembered in the settings (`state/sidePanelOpen`,
/// §4.10), closed at first. Read from the store now and on every
/// SettingsStore::changed. GUI thread. Registered for QML by ui as the
/// uncreatable type `SidePanelState`. Not final: QML's registration derives
/// from it.
class SidePanelState : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool open READ open NOTIFY openChanged FINAL)

 public:
  /// Reads and writes through `settings`, which must outlive this object.
  explicit SidePanelState(SettingsStore& settings, QObject* parent = nullptr);
  SidePanelState(const SidePanelState&) = delete;
  SidePanelState& operator=(const SidePanelState&) = delete;
  SidePanelState(SidePanelState&&) = delete;
  SidePanelState& operator=(SidePanelState&&) = delete;
  ~SidePanelState() override;

  [[nodiscard]] bool open() const noexcept { return open_; }
  /// Stores `open`; openChanged follows when it changes.
  Q_INVOKABLE void setOpen(bool open);

 Q_SIGNALS:
  void openChanged();

 private:
  void on_settings_changed();

  SettingsStore* settings_;
  bool open_;
};

}  // namespace mov::app
