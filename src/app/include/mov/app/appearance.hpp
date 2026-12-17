// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>

#include "mov/app/settings_store.hpp"
#include "mov/view/color_scheme.hpp"

namespace mov::app {

/// Light or dark (docs/gui-design.md §6.2, decision 49): the user's theme
/// preference, kept in the settings (`appearance/theme`), and the answer
/// view::resolve_dark gives for it and the platform's color scheme.
/// `Main.qml` binds `Tokens.dark` to `dark` once.
///
/// The platform's scheme comes from ui (QStyleHints is Qt Gui, which app
/// does not link): ui::follow_system_color_scheme calls set_system_scheme
/// now and on every change. Until then it is Unknown, which reads as light.
/// Registered for QML by ui as the uncreatable type `Appearance`
/// (src/ui/qml_types/app_types.hpp). Not final: QML's registration derives
/// from it.
class Appearance : public QObject {
  Q_OBJECT
  Q_PROPERTY(Theme theme READ theme WRITE setTheme NOTIFY themeChanged FINAL)
  Q_PROPERTY(bool dark READ dark NOTIFY darkChanged FINAL)

 public:
  /// view::ThemePreference, as QML names it (`Appearance.System`, ...).
  enum class Theme : std::uint8_t { System, Light, Dark };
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
  /// follows when it differs from the current one.
  void setTheme(Theme theme);

  /// Whether the theme is dark now.
  [[nodiscard]] bool dark() const noexcept { return dark_; }

  /// The platform's color scheme, from ui. Never stored: the platform says
  /// it again at the next start.
  void set_system_scheme(view::SystemScheme scheme);

 Q_SIGNALS:
  void themeChanged();
  void darkChanged();

 private:
  /// Takes the preference from the store when it changed there, then
  /// resolves dark again.
  void refresh();

  SettingsStore* settings_;
  view::ThemePreference preference_;
  view::SystemScheme system_ = view::SystemScheme::unknown;
  bool dark_;
};

/// The two names of a theme preference: app's for QML, view's for the
/// rules and the settings file.
[[nodiscard]] view::ThemePreference to_preference(
    Appearance::Theme theme) noexcept;
[[nodiscard]] Appearance::Theme to_theme(
    view::ThemePreference preference) noexcept;

}  // namespace mov::app
