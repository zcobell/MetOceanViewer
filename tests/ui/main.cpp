// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Catch2 main of the Qt tests (labels qt and gui). Qt needs one QGuiApplication
// per process, created before any test case, with the graphics API chosen
// first: the same startup steps as the application's main(). The
// application times its dispatches when a benchmark asks
// (timed_application.hpp).

#include <QLocale>
#include <QStyleHints>
#include <catch2/catch_session.hpp>

#include "mov/ui/fonts.hpp"
#include "mov/ui/startup.hpp"
#include "timed_application.hpp"

int main(int argc, char* argv[]) {
  // Text the tests compare (dates, numbers) follows the default locale; pin
  // it, or a run on a machine set to another region (macOS uses the user's
  // region settings) formats "Sept 30" or "0,30" and fails.
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  mov::ui::select_graphics_api();
  const mov::test::TimedApplication app(argc, argv);
  mov::ui::prepare_process();
  // A blinking text cursor keeps a window's frames changing: a test that
  // waits for them to settle would wait its whole timeout.
  mov::test::TimedApplication::styleHints()->setCursorFlashTime(0);
  // test_fonts.cpp checks the registration itself.
  static_cast<void>(mov::ui::register_fonts());
  return Catch::Session().run(argc, argv);
}
