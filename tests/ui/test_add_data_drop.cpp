// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Add data's drops and Data rows in the Shell (docs/gui-design.md §4.9,
// §6.6, §8): drags injected through Qt's platform input API
// (QWindowSystemInterface::handleDrag and handleDrop), as a file manager's
// drag arrives. Files on the map, mixed URLs, text refused, a folder
// refused, a drop with the dialog open, a drop on a modal's scrim; the
// dialog's rows and Cancel; and a project's Data row, its eye, Zoom to and
// Remove.

#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>

#include <QList>
#include <QMimeData>
#include <QObject>
#include <QPoint>
#include <QQuickItem>
#include <QString>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string_view>

#include "control_checklist.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "shell_rig.hpp"

namespace {

using namespace std::chrono_literals;
using mov::test::item_in;
using mov::test::item_named;
using mov::test::made_item_in;
using mov::test::part;
using mov::test::popup_named;
using mov::test::QuickHarness;
using mov::test::ScratchDir;
using mov::test::ShellRig;

[[nodiscard]] QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}

[[nodiscard]] QUrl fixture_url(std::string_view relative) {
  return url_of(mov::test::fixture(relative));
}

/// A drag of `urls` (text/uri-list), or of plain text.
[[nodiscard]] std::unique_ptr<QMimeData> urls_mime(const QList<QUrl>& urls) {
  auto mime = std::make_unique<QMimeData>();
  mime->setUrls(urls);
  return mime;
}

/// Drags `mime` into the window at `at`: whether the window takes it.
[[nodiscard]] bool drag_to(QuickHarness& harness, const QMimeData& mime,
                           QPoint at) {
  const QPlatformDragQtResponse response = QWindowSystemInterface::handleDrag(
      &harness.window(), &mime, at, Qt::CopyAction, Qt::LeftButton,
      Qt::NoModifier);
  return response.isAccepted();
}

/// The drag leaves the window.
void drag_leave(QuickHarness& harness) {
  static_cast<void>(QWindowSystemInterface::handleDrag(
      &harness.window(), nullptr, QPoint{}, Qt::IgnoreAction, Qt::NoButton,
      Qt::NoModifier));
}

/// Drags `mime` to `at` and drops it there: whether the drop was taken.
[[nodiscard]] bool drop_at(QuickHarness& harness, const QMimeData& mime,
                           QPoint at) {
  if (not drag_to(harness, mime, at)) {
    drag_leave(harness);
    return false;
  }
  const QPlatformDropQtResponse response = QWindowSystemInterface::handleDrop(
      &harness.window(), &mime, at, Qt::CopyAction, Qt::LeftButton,
      Qt::NoModifier);
  return response.isAccepted();
}

/// Over the map: the window's middle, clear of every card.
constexpr QPoint on_the_map{700, 450};

[[nodiscard]] bool overlay_shown(const QuickHarness& harness) {
  return item_named(harness, "dropOverlay")->isVisible();
}

}  // namespace

TEST_CASE("Files dropped on the map are added", "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const auto mime = urls_mime({fixture_url("io/imeds/msl_small.imeds")});

  REQUIRE(drag_to(harness, *mime, on_the_map));
  CHECK(overlay_shown(harness));
  drag_leave(harness);
  CHECK_FALSE(overlay_shown(harness));

  REQUIRE(drop_at(harness, *mime, on_the_map));
  CHECK_FALSE(overlay_shown(harness));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().projectLayers()->count() == 1; }, 30s));
  // Silently, with a toast: the dialog stays closed.
  CHECK_FALSE(rig.state().addData()->dialogOpen());
  CHECK_FALSE(
      popup_named(harness, "addDataDialog")->property("visible").toBool());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().notifications()->rowCount({}) > 0; }, 5s));
}

TEST_CASE("Of mixed URLs only the local files are added", "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  const auto mime =
      urls_mime({QUrl{QStringLiteral("https://example.org/gauges.nc")},
                 fixture_url("io/imeds/msl_small.imeds")});
  REQUIRE(drop_at(rig.harness, *mime, on_the_map));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().projectLayers()->count() == 1; }, 30s));
  CHECK(rig.state().addData()->files()->rowCount({}) == 0);
}

TEST_CASE("A drag with no local file is refused at drag-enter",
          "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  SECTION("text") {
    QMimeData text;
    text.setText(QStringLiteral("8534720"));
    CHECK_FALSE(drag_to(harness, text, on_the_map));
  }
  SECTION("web links only") {
    const auto links =
        urls_mime({QUrl{QStringLiteral("https://example.org/gauges.nc")}});
    CHECK_FALSE(drag_to(harness, *links, on_the_map));
  }
  CHECK_FALSE(overlay_shown(harness));
  drag_leave(harness);
  CHECK(rig.state().addData()->files()->rowCount({}) == 0);
}

TEST_CASE("A dropped folder is refused with a message", "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  std::filesystem::create_directory(dir / "stations");
  const auto mime = urls_mime({url_of(dir / "stations")});
  REQUIRE(drop_at(harness, *mime, on_the_map));
  QObject* const dialog = popup_named(harness, "addDataDialog");
  REQUIRE(mov::test::wait_until_opened(*dialog));
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("Folders aren't added")));
  CHECK(tree.contains(QStringLiteral("Add the files inside it instead.")));
  CHECK(rig.state().projectLayers()->count() == 0);

  // AddData hears of the close as it starts, before the exit transition:
  // the row goes at once.
  const auto closed_at_once = [&] {
    return not rig.state().addData()->dialogOpen() and
           rig.state().addData()->files()->rowCount({}) == 0;
  };
  SECTION("Done") {
    click_as_shown(harness, *item_named(harness, "doneButton"));
    CHECK(closed_at_once());
  }
  SECTION("Escape") {
    harness.press_key(Qt::Key_Escape);
    CHECK(closed_at_once());
  }
  REQUIRE(mov::test::wait_until_closed(*dialog));
}

TEST_CASE("A drop with the dialog open joins its list", "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  std::filesystem::create_directory(dir / "stations");
  const auto folder = urls_mime({url_of(dir / "stations")});
  REQUIRE(drop_at(harness, *folder, on_the_map));
  QObject* const dialog = popup_named(harness, "addDataDialog");
  REQUIRE(mov::test::wait_until_opened(*dialog));

  const auto mime = urls_mime({fixture_url("io/imeds/msl_small.imeds"),
                               fixture_url("io/adcirc/elevation_small.txt")});
  // Over the dialog itself: the drop area is above every popup.
  REQUIRE(drag_to(harness, *mime, on_the_map));
  CHECK(overlay_shown(harness));
  REQUIRE(drop_at(harness, *mime, on_the_map));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().addData()->pendingCount() == 0; }, 30s));
  CHECK(mov::test::is_open(*dialog));
  CHECK(rig.state().addData()->files()->rowCount({}) == 3);
  // Each row says its kind and where it is.
  const auto row_says = [&](const char* row) {
    return mov::test::accessible_description(*item_in(
        *made_item_in(*part(*dialog, "contentItem"), row), "openFile"));
  };
  CHECK(row_says("addFile1") == QStringLiteral("IMEDS · Added"));
  CHECK(row_says("addFile2") == QStringLiteral("ADCIRC ASCII · Needs options"));
  CHECK(rig.state().projectLayers()->count() == 1);
}

TEST_CASE("A drop on a modal's scrim is taken", "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject* const settings = popup_named(harness, "settingsDialog");
  mov::test::open_popup(*settings);
  const auto mime = urls_mime({fixture_url("io/imeds/msl_small.imeds")});
  // A corner: the scrim, outside the dialog.
  REQUIRE(drop_at(harness, *mime, QPoint{20, 780}));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().projectLayers()->count() == 1; }, 30s));
  CHECK(mov::test::is_open(*settings));
}

TEST_CASE("A project's Data row shows, hides, zooms to and removes it",
          "[ui][add_data]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  rig.state().sidePanel()->setOpen(true);
  rig.state().addData()->addFiles({fixture_url("io/imeds/msl_small.imeds")});
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  REQUIRE(mov::test::drive_until([&] { return projects.count() == 1; }, 30s));
  REQUIRE(mov::test::drive_until(
      [&] { return harness.find(QStringLiteral("projectRow0")) != nullptr; },
      5s));

  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(
      tree.contains(QStringLiteral("Button \"Show msl_small.imeds\" checked")));
  CHECK(tree.contains(QStringLiteral("\"Options for msl_small.imeds\"")));
  CHECK(tree.contains(
      QStringLiteral("Drop more files here or anywhere on the map")));

  QQuickItem* const row = item_named(harness, "projectRow0");
  const auto child = [row](const char* name) {
    QQuickItem* const found =
        mov::test::find_visual_child(*row, QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return found;
  };
  mov::test::check_eye_says_it(*child("eye"), true);
  click_as_shown(harness, *child("eye"));
  CHECK_FALSE(projects.layers()[0].shown);
  mov::test::check_eye_says_it(*child("eye"), false);
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("Button \"Show msl_small.imeds\" focused\n")));
  click_as_shown(harness, *child("eye"));
  CHECK(projects.layers()[0].shown);
  // The drop zone is a line now.
  CHECK(mov::test::drive_until(
      [&] { return item_named(harness, "dropZone")->height() == 36.0; }, 5s));

  // Zoom to and Remove are the menu's (test_project_menu.cpp has its rest).
  auto* const menu = row->findChild<QObject*>("projectMenu");
  REQUIRE(menu != nullptr);
  const auto choose = [&](const char* name) {
    click_as_shown(harness, *child("menuButton"));
    REQUIRE(mov::test::wait_until_opened(*menu));
    auto* const chosen =
        menu->findChild<QQuickItem*>(QString::fromLatin1(name));
    REQUIRE(chosen != nullptr);
    click_as_shown(harness, *chosen);
  };
  int zooms = 0;
  QObject::connect(&projects, &mov::app::ProjectLayerListModel::zoomRequested,
                   [&zooms] { ++zooms; });
  choose("zoomTo");
  CHECK(zooms == 1);

  REQUIRE(mov::test::wait_until_closed(*menu));
  choose("remove");
  // The menu closes first, then the row goes.
  CHECK(mov::test::drive_until([&] { return projects.count() == 0; }, 5s));
  REQUIRE(mov::test::drive_until(
      [&] { return harness.find(QStringLiteral("projectRow0")) == nullptr; },
      5s));
}
