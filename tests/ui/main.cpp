// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Catch2 main of the Qt tests (labels qt and gui). Qt needs one QGuiApplication
// per process, created before any test case, with the graphics API chosen
// first: the same startup steps as the application's main(). The
// application times its dispatches when a benchmark asks
// (timed_application.hpp).

#include <catch2/catch_session.hpp>

#include "mov/ui/fonts.hpp"
#include "mov/ui/startup.hpp"
#include "timed_application.hpp"

int main(int argc, char* argv[]) {
  mov::ui::select_graphics_api();
  const mov::test::TimedApplication app(argc, argv);
  mov::ui::prepare_process();
  // test_fonts.cpp checks the registration itself.
  static_cast<void>(mov::ui::register_fonts());
  return Catch::Session().run(argc, argv);
}
