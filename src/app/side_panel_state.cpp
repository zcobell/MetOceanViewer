// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/side_panel_state.hpp"

#include <QObject>

#include "mov/app/settings_store.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

SidePanelState::SidePanelState(SettingsStore& settings, QObject* parent)
    : QObject{parent},
      settings_{&settings},
      open_{settings.current().remembered.side_panel_open} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &SidePanelState::on_settings_changed);
}

SidePanelState::~SidePanelState() = default;

void SidePanelState::setOpen(bool open) {
  if (open == settings_->current().remembered.side_panel_open) {
    return;
  }
  settings_->update([open](view::UserSettings& settings) {
    settings.remembered.side_panel_open = open;
  });
}

void SidePanelState::on_settings_changed() {
  const bool open = settings_->current().remembered.side_panel_open;
  if (open != open_) {
    open_ = open;
    Q_EMIT openChanged();
  }
}

}  // namespace mov::app
