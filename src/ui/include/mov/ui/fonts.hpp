// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QStringList>
#include <span>
#include <string_view>

#include "mov/ui/app_identity.hpp"

/// The fonts compiled into the application (docs/gui-design.md §7): Inter
/// for text, Material Symbols Rounded for icons, both resources of the
/// MetOceanViewer.Design QML module (src/ui/qml/design/fonts/).
namespace mov::ui {

/// The family of the text font, and of the application font.
inline constexpr std::string_view body_font_family = "Inter";
/// The family of the icon font (also Icons.fontFamily in QML).
inline constexpr std::string_view icon_font_family = "Material Symbols Rounded";
/// The application font's size in pixels, which is the body token of the
/// type scale (docs/gui-design.md §6.1): text that sets no font is body
/// text. Tokens (QML, G3a) takes its body size from this or a test pins the
/// two equal.
inline constexpr int body_font_pixel_size = 13;

/// What register_fonts() did.
struct FontRegistration {
  /// The families Qt registered from the bundled files it loaded
  /// (QFontDatabase::applicationFontFamilies), each once.
  QStringList families;
  /// The resource paths of the bundled files Qt could not load.
  QStringList failed;
};

/// Registers each of `files` in app_identity::design_fonts_dir (by default
/// every font the Design module carries) with QFontDatabase, then makes
/// body_font_family at body_font_pixel_size the application font. A file
/// that is missing or that Qt cannot load is logged (qWarning) and listed in
/// `failed`. Call it once, after the QGuiApplication exists and before a QML
/// engine loads; the --self-test checks the result (mov/ui/self_test.hpp,
/// check_fonts).
[[nodiscard]] FontRegistration register_fonts(
    std::span<const std::string_view> files = app_identity::bundled_font_files);

}  // namespace mov::ui
