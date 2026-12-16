// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/fonts.hpp"

#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QString>
#include <QStringList>
#include <QUtf8StringView>
#include <QtLogging>
#include <span>
#include <string_view>

#include "mov/ui/app_identity.hpp"

namespace mov::ui {

FontRegistration register_fonts(std::span<const std::string_view> files) {
  FontRegistration registration;
  const QString dir =
      QUtf8StringView{app_identity::design_fonts_dir}.toString();
  for (const std::string_view file : files) {
    const QString path = dir + u'/' + QUtf8StringView{file}.toString();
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
