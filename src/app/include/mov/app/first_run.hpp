// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/settings_store.hpp"

namespace mov::app {

/// The first-run card (docs/gui-design.md §6.6, decision 76): shown until
/// the user dismisses it, and never again after, since the dismissal is
/// remembered in the settings (`state/firstRunDismissed`, §4.10). The card
/// also says whether the update check is on (`updates/enabled`), so it
/// never claims a check the user has turned off.
///
/// Both values are read from the store, now and on every
/// SettingsStore::changed, so a change made elsewhere (the Settings dialog)
/// reaches the card. GUI thread. Registered for QML by ui as the
/// uncreatable type `FirstRun`. Not final: QML's registration derives from
/// it.
class FirstRun : public QObject {
  Q_OBJECT
  /// Whether the card shows: it has not been dismissed.
  Q_PROPERTY(bool shown READ shown NOTIFY shownChanged FINAL)
  /// Whether the update check is on, which the card's note says.
  Q_PROPERTY(
      bool updateCheckOn READ updateCheckOn NOTIFY updateCheckOnChanged FINAL)

 public:
  /// Reads and writes through `settings`, which must outlive this object.
  explicit FirstRun(SettingsStore& settings, QObject* parent = nullptr);
  FirstRun(const FirstRun&) = delete;
  FirstRun& operator=(const FirstRun&) = delete;
  FirstRun(FirstRun&&) = delete;
  FirstRun& operator=(FirstRun&&) = delete;
  ~FirstRun() override;

  [[nodiscard]] bool shown() const noexcept { return shown_; }
  [[nodiscard]] bool updateCheckOn() const noexcept { return update_check_on_; }

  /// The user closed the card: remembered in the settings, which save it;
  /// shownChanged follows. Nothing happens once it is dismissed.
  Q_INVOKABLE void dismiss();

 Q_SIGNALS:
  void shownChanged();
  void updateCheckOnChanged();

 private:
  /// Takes both values from the store; emits for each that changed, after
  /// both are updated.
  void on_settings_changed();

  SettingsStore* settings_;
  bool shown_;
  bool update_check_on_;
};

}  // namespace mov::app
