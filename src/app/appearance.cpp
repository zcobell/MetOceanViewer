// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/appearance.hpp"

#include <QObject>

#include "mov/app/settings_store.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

Appearance::Appearance(SettingsStore& settings, QObject* parent)
    : QObject{parent},
      settings_{&settings},
      preference_{settings.current().preferences.theme},
      dark_{view::resolve_dark(preference_, system_)} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &Appearance::refresh);
}

Appearance::~Appearance() = default;

Appearance::Theme Appearance::theme() const noexcept {
  return to_theme(preference_);
}

void Appearance::setTheme(Theme theme) {
  settings_->update([theme](view::UserSettings& settings) {
    settings.preferences.theme = to_preference(theme);
  });
}

void Appearance::set_system_scheme(view::SystemScheme scheme) {
  system_ = scheme;
  refresh();
}

void Appearance::refresh() {
  const view::ThemePreference stored = settings_->current().preferences.theme;
  if (stored != preference_) {
    preference_ = stored;
    Q_EMIT themeChanged();
  }
  if (const bool dark = view::resolve_dark(preference_, system_);
      dark != dark_) {
    dark_ = dark;
    Q_EMIT darkChanged();
  }
}

view::ThemePreference to_preference(Appearance::Theme theme) noexcept {
  switch (theme) {
    case Appearance::Theme::Light:
      return view::ThemePreference::light;
    case Appearance::Theme::Dark:
      return view::ThemePreference::dark;
    case Appearance::Theme::System:
      break;
  }
  return view::ThemePreference::system;
}

Appearance::Theme to_theme(view::ThemePreference preference) noexcept {
  switch (preference) {
    case view::ThemePreference::light:
      return Appearance::Theme::Light;
    case view::ThemePreference::dark:
      return Appearance::Theme::Dark;
    case view::ThemePreference::system:
      break;
  }
  return Appearance::Theme::System;
}

}  // namespace mov::app
