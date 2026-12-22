// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Catch2 main of the app layer's Qt tests: one QCoreApplication per process
// (Qt Core only: app links no Qt Gui), created before any test case. It runs
// no event loop; a test that needs one runs it through
// mov::test::drive_until.

#include <QCoreApplication>
#include <QLocale>
#include <catch2/catch_session.hpp>

int main(int argc, char* argv[]) {
  const QCoreApplication app(argc, argv);
  // Text the tests compare (dates, numbers) follows the default locale; pin
  // it, or a run on a machine set to another region (macOS uses the user's
  // region settings) formats "Sept 30" or "0,30" and fails.
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  return Catch::Session().run(argc, argv);
}
