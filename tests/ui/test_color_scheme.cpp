// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The platform's color scheme reaching Appearance (mov/ui/color_scheme.hpp;
// docs/gui-design.md §6.2). The offscreen platform says Unknown and does
// not change its mind, so a change is the signal QStyleHints would emit.

#include <QGuiApplication>
#include <QMetaObject>
#include <QStyleHints>
#include <Qt>
#include <catch2/catch_test_macros.hpp>
#include <memory>

#include "mov/app/appearance.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/ui/color_scheme.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/settings.hpp"

using mov::app::Appearance;
using mov::view::SystemScheme;

TEST_CASE("Qt's color schemes map onto the view's", "[ui][color_scheme]") {
  CHECK(mov::ui::to_system_scheme(Qt::ColorScheme::Unknown) ==
        SystemScheme::unknown);
  CHECK(mov::ui::to_system_scheme(Qt::ColorScheme::Light) ==
        SystemScheme::light);
  CHECK(mov::ui::to_system_scheme(Qt::ColorScheme::Dark) == SystemScheme::dark);
}

TEST_CASE("Appearance follows the platform's color scheme while it lives",
          "[ui][color_scheme]") {
  QStyleHints& hints = *QGuiApplication::styleHints();
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  auto appearance = std::make_unique<Appearance>(store);
  const QMetaObject::Connection connection =
      mov::ui::follow_system_color_scheme(hints, *appearance);
  CHECK(connection);
  // Seeded from the platform now: offscreen, Unknown, which is light.
  CHECK(hints.colorScheme() == Qt::ColorScheme::Unknown);
  CHECK_FALSE(appearance->dark());

  Q_EMIT hints.colorSchemeChanged(Qt::ColorScheme::Dark);
  CHECK(appearance->dark());
  Q_EMIT hints.colorSchemeChanged(Qt::ColorScheme::Light);
  CHECK_FALSE(appearance->dark());

  // The connection goes with the Appearance.
  appearance.reset();
  CHECK_FALSE(connection);
  Q_EMIT hints.colorSchemeChanged(Qt::ColorScheme::Dark);
  // The application-wide hints are told the offscreen platform's answer
  // again, for whatever follows them in this process.
  Q_EMIT hints.colorSchemeChanged(Qt::ColorScheme::Unknown);
}
