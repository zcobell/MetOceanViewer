// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/appearance.hpp"

#include <QObject>
#include <utility>

#include "mov/app/settings_store.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

Appearance::Appearance(SettingsStore& settings, QObject* parent)
    : QObject{parent},
      settings_{&settings},
      preference_{settings.current().preferences.theme},
      dark_{view::resolve_dark(preference_, system_scheme_)},
      reduce_motion_{settings.current().preferences.reduce_motion} {
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &Appearance::on_inputs_changed);
}

Appearance::~Appearance() = default;

Appearance::Theme Appearance::theme() const noexcept {
  return to_theme(preference_);
}

void Appearance::setTheme(Theme theme) {
  if (std::to_underlying(theme) > std::to_underlying(Theme::Dark)) {
    qWarning("appearance: theme %d is not a theme; kept the current one",
             static_cast<int>(theme));
    return;
  }
  settings_->update([theme](view::UserSettings& settings) {
    settings.preferences.theme = to_preference(theme);
  });
}

void Appearance::setReduceMotion(bool reduce) {
  settings_->update([reduce](view::UserSettings& settings) {
    settings.preferences.reduce_motion = reduce;
  });
}

void Appearance::set_system_scheme(view::SystemScheme scheme) {
  system_scheme_ = scheme;
  on_inputs_changed();
}

void Appearance::on_inputs_changed() {
  const view::ThemePreference preference =
      settings_->current().preferences.theme;
  const bool dark = view::resolve_dark(preference, system_scheme_);
  const bool theme_changed = preference != preference_;
  const bool dark_changed = dark != dark_;
  preference_ = preference;
  dark_ = dark;
  const bool reduce_motion = settings_->current().preferences.reduce_motion;
  const bool reduce_motion_changed = reduce_motion != reduce_motion_;
  reduce_motion_ = reduce_motion;
  if (theme_changed) {
    Q_EMIT themeChanged();
  }
  if (dark_changed) {
    Q_EMIT darkChanged();
  }
  if (reduce_motion_changed) {
    Q_EMIT reduceMotionChanged();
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
