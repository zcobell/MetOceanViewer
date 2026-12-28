// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The files the system asks to open (mov/ui/files_to_open.hpp,
// docs/phase6-design.md §6.6): the command line's words, and macOS's
// QFileOpenEvent, sent here as Qt sends it, on every platform. They reach the
// composition root's Add data, without its window.

#include <QCoreApplication>
#include <QDir>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <memory>
#include <ranges>
#include <string_view>

#include "mov/app/add_data.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/to_list.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/ui/files_to_open.hpp"

namespace {

using mov::ui::files_named;
using mov::ui::FilesToOpen;

[[nodiscard]] QUrl fixture_url(std::string_view relative) {
  return QUrl::fromLocalFile(
      QString::fromStdU16String(mov::test::fixture(relative).u16string()));
}

/// As Qt tells of a file opened from the Finder. Whether it was taken.
bool send_open(const QUrl& file) {
  QFileOpenEvent event{file};
  return QCoreApplication::sendEvent(qGuiApp, &event);
}

/// An application without its window, in a directory of its own.
struct Rig {
  mov::test::ScratchDir dir;
  std::unique_ptr<mov::ui::CompositionRoot> root =
      std::make_unique<mov::ui::CompositionRoot>(
          mov::app::AppServicesOptions::in_directory(dir.path()),
          mov::ui::NoMapboxCheck{});

  [[nodiscard]] mov::app::AddData& add_data() const {
    return *root->state().addData();
  }
  /// The files Add data was given, in the order they came.
  [[nodiscard]] QStringList names() const {
    return mov::app::to_list(add_data().files()->files() |
                             std::views::transform(&mov::app::AddFile::name));
  }
};

}  // namespace

TEST_CASE("The command line's words that are no options name files",
          "[ui][files_to_open]") {
  const mov::test::ScratchDir dir;
  const QDir folder{dir.path()};
  const QString app = QStringLiteral("metoceanviewer");
  const QString absolute = folder.absoluteFilePath(QStringLiteral("b.nc"));

  CHECK(files_named({}, folder).isEmpty());
  CHECK(files_named({app}, folder).isEmpty());
  CHECK(files_named(
            {app, QStringLiteral("--unknown"), QStringLiteral("-x"), QString{}},
            folder)
            .isEmpty());
  // From the folder, wherever the tests run; an absolute path as it is; in
  // their order; no part of a name is taken for a URL's.
  CHECK(files_named({app, QStringLiteral("storm 100%.movs"), absolute,
                     QStringLiteral("a#1?.mvs")},
                    folder) ==
        QList<QUrl>{QUrl::fromLocalFile(folder.absoluteFilePath(
                        QStringLiteral("storm 100%.movs"))),
                    QUrl::fromLocalFile(absolute),
                    QUrl::fromLocalFile(
                        folder.absoluteFilePath(QStringLiteral("a#1?.mvs")))});
  CHECK(files_named({app, QStringLiteral("a#1?.mvs")}, folder)
            .constFirst()
            .toLocalFile() ==
        folder.absoluteFilePath(QStringLiteral("a#1?.mvs")));
}

TEST_CASE("A file to open waits until Add data can take it",
          "[ui][files_to_open]") {
  const Rig rig;
  FilesToOpen files{*qGuiApp, {fixture_url("io/imeds/msl_small.imeds")}};
  CHECK(send_open(fixture_url("io/imeds/mllw_small.imeds")));
  CHECK(rig.names().isEmpty());

  files.deliver_to(rig.add_data());
  CHECK(rig.names() == QStringList{QStringLiteral("msl_small.imeds"),
                                   QStringLiteral("mllw_small.imeds")});
  // Once: what was kept is gone, and a file opened now is given at once.
  CHECK(send_open(fixture_url("io/imeds/tabs.imeds")));
  CHECK(rig.names() == QStringList{QStringLiteral("msl_small.imeds"),
                                   QStringLiteral("mllw_small.imeds"),
                                   QStringLiteral("tabs.imeds")});
}

TEST_CASE("An application started without a file adds none",
          "[ui][files_to_open]") {
  const Rig rig;
  FilesToOpen files{*qGuiApp, {}};
  files.deliver_to(rig.add_data());
  CHECK(rig.names().isEmpty());
  CHECK_FALSE(rig.add_data().dialogOpen());
}

TEST_CASE("A file opened while the application closes goes nowhere",
          "[ui][files_to_open]") {
  Rig rig;
  FilesToOpen files{*qGuiApp, {}};
  files.deliver_to(rig.add_data());
  rig.root.reset();
  CHECK(send_open(fixture_url("io/imeds/tabs.imeds")));
}
