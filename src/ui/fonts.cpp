// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/fonts.hpp"

#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QString>
#include <QStringList>
#include <QUtf8StringView>
#include <QtLogging>

#include "mov/ui/app_identity.hpp"

namespace mov::ui {

namespace {

// qt_add_qml_module puts RESOURCES under /qt/qml/<URI path>/, keeping their
// path relative to the module's directory (src/ui/qml/design/CMakeLists.txt).
[[nodiscard]] QString bundled_fonts_dir() {
  return QStringLiteral(":/qt/qml/") +
         QUtf8StringView{app_identity::qml_module}.toString() +
         QStringLiteral("/Design/fonts");
}

}  // namespace

FontRegistration register_fonts() {
  FontRegistration registration;
  const QDir dir(bundled_fonts_dir());
  for (const QString& name :
       dir.entryList({QStringLiteral("*.ttf")}, QDir::Files, QDir::Name)) {
    const QString path = dir.filePath(name);
    const int id = QFontDatabase::addApplicationFont(path);
    if (id < 0) {
      qWarning("Cannot load the bundled font %ls", qUtf16Printable(path));
      registration.failed.append(path);
      continue;
    }
    for (const QString& family : QFontDatabase::applicationFontFamilies(id)) {
      if (not registration.families.contains(family)) {
        registration.families.append(family);
      }
    }
  }
  QFont body(QUtf8StringView{body_font_family}.toString());
  body.setPixelSize(body_font_pixel_size);
  QGuiApplication::setFont(body);
  return registration;
}

}  // namespace mov::ui
