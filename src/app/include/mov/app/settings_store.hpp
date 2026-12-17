// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <concepts>

#include "mov/view/settings.hpp"

namespace mov::app {

/// The user's current settings (docs/gui-design.md §4.10), on the GUI
/// thread. A view-model reads current() and changes a value with
/// update(); changed() tells the others, the SettingsWriter included,
/// which saves them. Seeded from the file read in main() (decision 87).
class SettingsStore final : public QObject {
  Q_OBJECT

 public:
  explicit SettingsStore(const view::UserSettings& initial,
                         QObject* parent = nullptr);
  SettingsStore(const SettingsStore&) = delete;
  SettingsStore& operator=(const SettingsStore&) = delete;
  SettingsStore(SettingsStore&&) = delete;
  SettingsStore& operator=(SettingsStore&&) = delete;
  ~SettingsStore() override;

  [[nodiscard]] const view::UserSettings& current() const noexcept {
    return current_;
  }

  /// Replaces the settings; when they differ from the current ones,
  /// emits changed() once. On the store's thread.
  void set(const view::UserSettings& next);

  /// Applies `edit` to a copy of the settings, then set()s it.
  template <std::invocable<view::UserSettings&> F>
  void update(F edit) {
    view::UserSettings next = current_;
    edit(next);
    set(next);
  }

 Q_SIGNALS:
  void changed();

 private:
  view::UserSettings current_;
};

}  // namespace mov::app
