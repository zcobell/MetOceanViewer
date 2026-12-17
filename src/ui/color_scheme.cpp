// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/color_scheme.hpp"

#include <QObject>
#include <QStyleHints>
#include <Qt>

#include "mov/app/appearance.hpp"
#include "mov/view/color_scheme.hpp"

namespace mov::ui {

view::SystemScheme to_system_scheme(Qt::ColorScheme scheme) noexcept {
  switch (scheme) {
    case Qt::ColorScheme::Light:
      return view::SystemScheme::light;
    case Qt::ColorScheme::Dark:
      return view::SystemScheme::dark;
    case Qt::ColorScheme::Unknown:
      break;
  }
  return view::SystemScheme::unknown;
}

void follow_system_color_scheme(const QStyleHints& hints,
                                app::Appearance& appearance) {
  appearance.set_system_scheme(to_system_scheme(hints.colorScheme()));
  QObject::connect(&hints, &QStyleHints::colorSchemeChanged, &appearance,
                   [&appearance](Qt::ColorScheme scheme) {
                     appearance.set_system_scheme(to_system_scheme(scheme));
                   });
}

}  // namespace mov::ui
