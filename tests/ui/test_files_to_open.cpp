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
#include <QWindow>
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

/// An application with a bare window in place of its own, in a directory of
/// its own.
struct Rig {
  mov::test::ScratchDir dir;
  std::unique_ptr<mov::ui::CompositionRoot> root =
      std::make_unique<mov::ui::CompositionRoot>(
          mov::app::AppServicesOptions::in_directory(dir.path()),
          mov::ui::NoMapboxCheck{});
  std::unique_ptr<QWindow> window = std::make_unique<QWindow>();

  [[nodiscard]] mov::app::AddData& add_data() const {
    return *root->state().addData();
  }
  [[nodiscard]] QDir folder() const { return QDir{dir.path()}; }
  /// A copy of a fixture in the folder, as the user there names it. The
  /// fixture itself may be on another drive than the folder, and then no
  /// relative path leads to it.
  [[nodiscard]] QString typed(std::string_view relative) const {
    const std::filesystem::path from = mov::test::fixture(relative);
    std::filesystem::copy_file(from, dir.path() / from.filename());
    return QString::fromStdU16String(from.filename().u16string());
  }
  /// The same file as the system names it.
  [[nodiscard]] QUrl url_of(const QString& name) const {
    return QUrl::fromLocalFile(folder().absoluteFilePath(name));
  }
  /// The command line of the application started with `words`.
  [[nodiscard]] static QStringList started_with(const QStringList& words) {
    return QStringList{QStringLiteral("metoceanviewer")} + words;
  }
  void deliver(FilesToOpen& files) const {
    files.deliver_to(add_data(), *window);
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
  // "--" ends the options, once, and is no file.
  CHECK(
      files_named({app, QStringLiteral("--"), QStringLiteral("-a.nc"),
                   QStringLiteral("--")},
                  folder) ==
      QList<QUrl>{
          QUrl::fromLocalFile(folder.absoluteFilePath(QStringLiteral("-a.nc"))),
          QUrl::fromLocalFile(folder.absoluteFilePath(QStringLiteral("--")))});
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

TEST_CASE("The command line's options are told from its files",
          "[ui][files_to_open]") {
  using mov::ui::options_in;
  const QString app = QStringLiteral("metoceanviewer");
  CHECK(options_in({}).isEmpty());
  CHECK(options_in({app, QStringLiteral("a.nc"), QString{}}).isEmpty());
  CHECK(options_in({app, QStringLiteral("--help"), QStringLiteral("a.nc"),
                    QStringLiteral("-x")}) ==
        QStringList{QStringLiteral("--help"), QStringLiteral("-x")});
  CHECK(options_in({app, QStringLiteral("-x"), QStringLiteral("--"),
                    QStringLiteral("-a.nc")}) ==
        QStringList{QStringLiteral("-x")});
}

TEST_CASE("A file to open waits until Add data can take it",
          "[ui][files_to_open]") {
  const Rig rig;
  FilesToOpen files{*qGuiApp,
                    Rig::started_with({rig.typed("io/imeds/msl_small.imeds")}),
                    rig.folder()};
  CHECK(send_open(fixture_url("io/imeds/mllw_small.imeds")));
  CHECK(rig.names().isEmpty());

  rig.deliver(files);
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
  FilesToOpen files{*qGuiApp, Rig::started_with({}), rig.folder()};
  rig.deliver(files);
  CHECK(rig.names().isEmpty());
  CHECK_FALSE(rig.add_data().dialogOpen());
}

TEST_CASE("A file opened while the application closes goes nowhere",
          "[ui][files_to_open]") {
  Rig rig;
  FilesToOpen files{*qGuiApp, Rig::started_with({}), rig.folder()};
  rig.deliver(files);
  rig.window.reset();
  rig.root.reset();
  CHECK(send_open(fixture_url("io/imeds/tabs.imeds")));
}

// macOS: the command line's files come as events too (files_to_open.hpp).
TEST_CASE("A file named at the start and again by the system is taken once",
          "[ui][files_to_open]") {
  const Rig rig;
  const QString name = rig.typed("io/imeds/tabs.imeds");
  const QUrl file = rig.url_of(name);

  SECTION("a relative path: one event is the system's, the next the user's") {
    FilesToOpen files{*qGuiApp, Rig::started_with({name}), rig.folder()};
    SECTION("before the window is loaded") {
      CHECK(send_open(file));
      rig.deliver(files);
    }
    SECTION("after it") {
      rig.deliver(files);
      CHECK(send_open(file));
    }
    CHECK(rig.names() == QStringList{name});
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name, name});
  }
  SECTION("named twice: two events") {
    FilesToOpen files{*qGuiApp,
                      Rig::started_with({name, QStringLiteral("./") + name}),
                      rig.folder()};
    rig.deliver(files);
    CHECK(send_open(file));
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name, name});
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name, name, name});
  }
  SECTION(
      "an absolute path: Qt drops the system's event, so any is the user's") {
    FilesToOpen files{*qGuiApp, Rig::started_with({file.toLocalFile()}),
                      rig.folder()};
    rig.deliver(files);
    CHECK(rig.names() == QStringList{name});
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name, name});
  }
#ifndef Q_OS_WIN  // a link needs a privilege there, and no event comes
  SECTION("the folder has two names, and the system uses the other") {
    // As /tmp is /private/tmp on macOS.
    const std::filesystem::path link = rig.dir / "link";
    std::filesystem::create_directory_symlink(rig.dir.path(), link);
    FilesToOpen files{*qGuiApp, Rig::started_with({name}), QDir{link}};
    rig.deliver(files);
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name});
    CHECK(send_open(file));
    CHECK(rig.names() == QStringList{name, name});
  }
#endif
  SECTION("another file is not affected") {
    FilesToOpen files{*qGuiApp, Rig::started_with({name}), rig.folder()};
    rig.deliver(files);
    CHECK(send_open(fixture_url("io/imeds/msl_small.imeds")));
    CHECK(rig.names() == QStringList{name, QStringLiteral("msl_small.imeds")});
  }
}
