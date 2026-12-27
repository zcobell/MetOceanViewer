// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QtCore/QtTypes>

#include "mov/app/settings_store.hpp"
#include "mov/view/color_scheme.hpp"

namespace mov::app {

/// How the application looks: light or dark, and whether it moves.
///
/// Light or dark (docs/gui-design.md §6.2, decision 49): the user's theme
/// preference, kept in the settings (`appearance/theme`), and the answer
/// view::resolve_dark gives for it and the platform's color scheme.
/// `Main.qml` binds `Tokens.dark` to `dark` once.
///
/// The platform's scheme comes from ui (QStyleHints is Qt Gui, which app
/// does not link): ui::follow_system_color_scheme calls set_system_scheme
/// now and on every change. Until then it is Unknown, which reads as light.
/// `setTheme` is camelCase because it is the QML property's writer;
/// `set_system_scheme` is a C++ API for ui, in the house style.
/// `reduceMotion` is the user's wish that nothing move
/// (`appearance/reduceMotion`, docs/gui-design.md §6.7), off at first;
/// `Main.qml` binds `Tokens.motion` to it and the renderer.
/// Registered for QML by ui as the uncreatable type `Appearance`
/// (src/ui/qml_types/app_types.hpp). Not final: QML's registration derives
/// from it.
class Appearance : public QObject {
  Q_OBJECT
  Q_PROPERTY(Theme theme READ theme WRITE setTheme NOTIFY themeChanged FINAL)
  Q_PROPERTY(bool dark READ dark NOTIFY darkChanged FINAL)
  Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY
                 reduceMotionChanged FINAL)

 public:
  /// view::ThemePreference, as QML names it (`Appearance.System`, ...).
  /// Dark stays last: setTheme rejects anything above it.
  enum class Theme : quint8 { System, Light, Dark };
  Q_ENUM(Theme)

  /// Reads and writes the preference through `settings`, which must
  /// outlive this object; on the store's thread.
  explicit Appearance(SettingsStore& settings, QObject* parent = nullptr);
  Appearance(const Appearance&) = delete;
  Appearance& operator=(const Appearance&) = delete;
  Appearance(Appearance&&) = delete;
  Appearance& operator=(Appearance&&) = delete;
  ~Appearance() override;

  [[nodiscard]] Theme theme() const noexcept;
  /// Stores the user's choice in the settings, which save it; themeChanged
  /// follows when it differs from the current one. A value that is none of
  /// the three (an int from QML) is logged and ignored.
  void setTheme(Theme theme);

  /// Whether the theme is dark now.
  [[nodiscard]] bool dark() const noexcept { return dark_; }

  [[nodiscard]] bool reduceMotion() const noexcept { return reduce_motion_; }
  /// Stores the choice in the settings, which save it; reduceMotionChanged
  /// follows when it differs from the current one.
  void setReduceMotion(bool reduce);

  /// The platform's color scheme, from ui. Never stored: the platform says
  /// it again at the next start.
  ///
  /// Precondition: `scheme` is the platform's own answer, never one the
  /// app requested through QStyleHints::setColorScheme (which
  /// colorScheme() then reports): a requested scheme fed back here would
  /// keep a Light or Dark choice in place after the user picks System.
  void set_system_scheme(view::SystemScheme scheme);

 Q_SIGNALS:
  void themeChanged();
  void darkChanged();
  void reduceMotionChanged();

 private:
  /// Takes the preferences from the store and resolves dark again; updates
  /// all before it emits, so a themeChanged slot already sees the new
  /// dark.
  void on_inputs_changed();

  SettingsStore* settings_;
  view::ThemePreference preference_;
  view::SystemScheme system_scheme_ = view::SystemScheme::unknown;
  bool dark_;
  bool reduce_motion_;
};

/// The two names of a theme preference: app's for QML, view's for the
/// rules and the settings file.
[[nodiscard]] view::ThemePreference to_preference(
    Appearance::Theme theme) noexcept;
[[nodiscard]] Appearance::Theme to_theme(
    view::ThemePreference preference) noexcept;

}  // namespace mov::app
