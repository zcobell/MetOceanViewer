// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Qt tests that need no display or GL (label qt, QT_QPA_PLATFORM=offscreen),
// so they run on every CI platform.

#include <QCoreApplication>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QtEnvironmentVariables>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>

#include "maplibre_provider.hpp"
#include "mov/core/version.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/ui/self_test.hpp"
#include "mov/ui/startup.hpp"

TEST_CASE("The application reports its identity and the project version") {
  CHECK(QCoreApplication::applicationName() ==
        QStringLiteral("MetOceanViewer"));
  CHECK(QCoreApplication::applicationName().toStdString() ==
        mov::ui::app_identity::name);
  CHECK(QCoreApplication::applicationVersion() ==
        QString::fromUtf8(mov::core::version()));
  // QSettings and the platform identity derive from these (plan §6.19).
  CHECK(QCoreApplication::organizationName() ==
        QStringLiteral("MetOceanViewer"));
  CHECK(QCoreApplication::organizationDomain() ==
        QStringLiteral("zcobell.github.io"));
  // The Linux .desktop entry is <app id>.desktop (cmake/Packaging.cmake).
  CHECK(QGuiApplication::desktopFileName() ==
        QStringLiteral("io.github.zcobell.metoceanviewer"));
  CHECK(QGuiApplication::desktopFileName().toStdString() ==
        mov::ui::app_identity::id);
  // A wrong resource path gives a null icon, not an error.
  CHECK_FALSE(QGuiApplication::windowIcon().pixmap(64).isNull());
}

TEST_CASE("Qt Location loads the maplibre geoservices plugin") {
  mov::test::require_maplibre_provider();
}

TEST_CASE("--self-test and --self-test=render are recognised") {
  using mov::ui::SelfTestMode;
  const QString app = QStringLiteral("metoceanviewer");
  CHECK(mov::ui::self_test_mode({app, QStringLiteral("--self-test")}) ==
        SelfTestMode::basic);
  CHECK(mov::ui::self_test_mode({app, QStringLiteral("--self-test=render")}) ==
        SelfTestMode::render);
  CHECK(mov::ui::self_test_mode({app}) == SelfTestMode::none);
  CHECK(mov::ui::self_test_mode({app, QStringLiteral("session.mvs")}) ==
        SelfTestMode::none);
}

// The build stages what a package ships (the maplibre plugin, proj.db), so
// the self-test passes here as it must in a package.
TEST_CASE("The self-test passes in the build tree") {
  // The test main() registered the fonts already; this registration is the
  // one the self-test sees.
  QFontDatabase::removeAllApplicationFonts();
  const mov::ui::FontRegistration fonts = mov::ui::register_fonts();
  std::ostringstream out;
  const bool passed = mov::ui::run_self_test(out, fonts);
  INFO(out.str());
  CHECK(passed);
  CHECK(out.str().find("self-test passed") != std::string::npos);
  CHECK(out.str().find("ok   fonts: ") != std::string::npos);
  // It names the database it checked: the staged copy. Compared as files, not
  // as text: the report spells the path as Qt does (forward slashes,
  // normalized), std::filesystem as the platform does.
  const std::string report = out.str();
  const std::string_view label = "PROJ database: ";
  const auto at = report.find(label);
  REQUIRE(at != std::string::npos);
  const auto from = at + label.size();
  const std::filesystem::path named{
      report.substr(from, report.find('\n', from) - from)};
  const auto staged = mov::ui::packaged_projection_data_dir() / "proj.db";
  CHECK(std::filesystem::equivalent(named, staged));
}

// The PROJ check can fail: a directory without proj.db is no database, and
// the report says where it looked.
TEST_CASE("The self-test fails without the PROJ database") {
  const QTemporaryDir empty;
  REQUIRE(empty.isValid());
  REQUIRE(qputenv("MOV_PROJ_DATA", empty.path().toUtf8()));
  std::ostringstream out;
  // Fonts as registered, so only the PROJ check fails.
  const mov::ui::FontRegistration fonts{
      .families = {QStringLiteral("Inter"),
                   QStringLiteral("Material Symbols Rounded")},
      .failed = {}};
  const bool passed = mov::ui::run_self_test(out, fonts);
  qunsetenv("MOV_PROJ_DATA");
  INFO(out.str());
  CHECK_FALSE(passed);
  CHECK(out.str().find("FAIL PROJ database: no usable proj.db; looked in") !=
        std::string::npos);
  CHECK(out.str().find("(from MOV_PROJ_DATA)") != std::string::npos);
}

// The font check can fail: a package whose binary lacks a font (a resource
// dropped from the Design module) must fail the smoke test. The check itself
// is tested in test_fonts.cpp.
TEST_CASE("The self-test fails without a bundled font") {
  std::ostringstream out;
  const bool passed = mov::ui::run_self_test(
      out, mov::ui::FontRegistration{.families = {QStringLiteral("Inter")},
                                     .failed = {}});
  INFO(out.str());
  CHECK_FALSE(passed);
  CHECK(out.str().find("FAIL fonts: not registered: Material Symbols "
                       "Rounded") != std::string::npos);
  CHECK(out.str().find("self-test FAILED") != std::string::npos);
}
