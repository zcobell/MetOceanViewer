// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What moves, and that it never makes anyone wait (docs/gui-design.md §6.7,
// decision 147; src/ui/qml/design/PopupMotion.qml, CardMotion.qml,
// Leaving.qml, src/ui/qml/DrawerMotion.qml, RowMotion.qml, ToastArea.qml).
// Tokens.motion is off by default; here it is on, and the clock of the
// animations is the test's: what is checked before time passes is the first
// frame.

#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>

#include <QList>
#include <QMimeData>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <iterator>
#include <map>
#include <optional>
#include <vector>

#include "control_checklist.hpp"
#include "map_beside_details.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/toast.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_animation.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

// A menu of two rows and a submenu, opened by a button; behind it a button that
// a click reaches only when nothing covers it.
constexpr const char* menu_over_button = R"(
  Button {
    objectName: "under"
    x: 0
    y: 60
    width: 200
    height: 120
    text: "Under"
    onClicked: parent.clicks += 1
  }
  Button {
    objectName: "opener"
    text: "Session"
    onClicked: menu.toggle()
    Menu {
      id: menu
      objectName: "menu"
      property int triggered: 0
      y: parent.height + Tokens.space1
      MenuRow { objectName: "first"; text: "First"; onTriggered: menu.triggered = 1 }
      MenuRow { objectName: "second"; text: "Second"; onTriggered: menu.triggered = 2 }
      Menu {
        objectName: "more"
        title: "More"
        MenuRow { text: "Third" }
      }
    }
  }
)";

constexpr const char* dialog_from_button = R"(
  Button {
    objectName: "opener"
    text: "Open"
    onClicked: dialog.open()
    ModalHost {
      id: dialog
      objectName: "dialog"
      title: "Question"
      contentItem: Item { implicitWidth: 200; implicitHeight: 100 }
    }
  }
)";

/// Turns motion on.
void let_move(QuickHarness& harness) {
  set_token_input(harness, "motion", true);
}

/// What a click on its button does to `popup`, without the event loop: the next
/// line sees the first frame.
void toggle(QObject& popup) {
  REQUIRE(QMetaObject::invokeMethod(&popup, "toggle"));
}

/// How far `popup` is drawn, 0 to 1.
double opacity_of(const QObject& popup) {
  return popup.property("opacity").toDouble();
}

const QObject& motion_of(const QObject& popup) {
  const auto* const motion = popup.property("motion").value<QObject*>();
  REQUIRE(motion != nullptr);
  return *motion;
}

/// The picture of what leaves now, if any.
QQuickItem* leaving(const QuickHarness& harness) {
  return harness.find(QStringLiteral("leaving"));
}

[[nodiscard]] bool wait_until_nothing_leaves(ManualAnimation& clock,
                                             const QuickHarness& harness) {
  return clock.pass_until([&harness] { return leaving(harness) == nullptr; });
}

/// Where the corner at the top left of `item` is drawn, its transforms applied.
QPointF drawn_at(const QQuickItem& item) {
  return item.mapToScene(QPointF{0.0, 0.0});
}

/// Where every item under `item` stands in its parent.
std::map<const QQuickItem*, QRectF> places_in(const QQuickItem& item) {
  std::map<const QQuickItem*, QRectF> places;
  const auto visit = [&places](const auto& self, const QQuickItem& at) -> void {
    places.emplace(&at, QRectF{at.position(), at.size()});
    std::ranges::for_each(at.childItems(),
                          [&](const QQuickItem* child) { self(self, *child); });
  };
  visit(visit, item);
  return places;
}

/// The Shell's popups that move, but the expanded chart, which needs a chart.
std::vector<QObject*> moving_popups(const ShellRig& rig) {
  std::vector<QObject*> popups;
  std::ranges::copy_if(rig.shell().findChildren<QObject*>(),
                       std::back_inserter(popups), [](const QObject* object) {
                         const QObject* const motion =
                             object->property("motion").value<QObject*>();
                         return motion != nullptr and
                                motion->property("popup").value<QObject*>() ==
                                    object and
                                object->objectName() != "expandedChart";
                       });
  return popups;
}

/// The Shell's CardMotion of `card`.
const QObject& card_motion_of(const ShellRig& rig, const QQuickItem& card) {
  const QList<QObject*> objects = rig.shell().findChildren<QObject*>();
  const auto motion =
      std::ranges::find_if(objects, [&card](const QObject* object) {
        return object->property("arrived").isValid() and
               object->property("card").value<QQuickItem*>() == &card;
      });
  REQUIRE(motion != objects.end());
  return **motion;
}

mov::app::Toast toast(const char* title) {
  return {.kind = mov::app::Toast::Kind::info,
          .message = {.title = QString::fromLatin1(title),
                      .body = QStringLiteral("Its body"),
                      .details = {}},
          .origin = std::nullopt};
}

}  // namespace

TEST_CASE("Nothing takes time unless Tokens.motion is on", "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, menu_over_button));
  for (const char* const duration :
       {"durationShort", "durationMedium", "durationLong"}) {
    INFO(duration);
    CHECK(token(harness, duration).toInt() == 0);
  }
  const QObject& menu = *popup_named(harness, "menu");
  harness.click(*item_named(harness, "opener"));
  CHECK(is_open(menu));
  CHECK(opacity_of(menu) == 1.0);
  harness.click(*item_named(harness, "opener"));
  CHECK_FALSE(menu.property("visible").toBool());
  CHECK(leaving(harness) == nullptr);

  let_move(harness);
  CHECK(token(harness, "durationShort").toInt() == 120);
  CHECK(token(harness, "durationMedium").toInt() == 200);
  CHECK(token(harness, "durationLong").toInt() == 300);
}

TEST_CASE("A menu grows out of its button, open from its first frame",
          "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, menu_over_button));
  ManualAnimation clock;
  let_move(harness);
  QObject& menu = *popup_named(harness, "menu");
  QQuickItem& opener = *item_named(harness, "opener");
  opener.forceActiveFocus();
  toggle(menu);
  // Not drawn yet, but open, with the focus.
  CHECK(is_open(menu));
  CHECK(menu.property("activeFocus").toBool());
  CHECK(opacity_of(menu) < 1.0);
  CHECK(motion_of(menu).property("scaleNow").toDouble() < 1.0);
  // Out of the button above it, about the corner beside it.
  CHECK(motion_of(menu).property("away").toPointF() == QPointF{0.0, -8.0});
  CHECK(motion_of(menu).property("origin").toPointF() == QPointF{0.0, 0.0});

  SECTION("it comes to its place") {
    REQUIRE(clock.pass_until(
        [&] { return motion_of(menu).property("arrived").toDouble() == 1.0; }));
    CHECK(opacity_of(menu) == 1.0);
    check_popup_gap(harness, opener, menu);
  }

  SECTION("its keys work at once") {
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Return);
    CHECK(menu.property("triggered").toInt() == 2);
    CHECK_FALSE(menu.property("visible").toBool());
  }

  SECTION("Escape closes it on its way in; the focus is back at once") {
    harness.press_key(Qt::Key_Escape);
    CHECK_FALSE(menu.property("visible").toBool());
    CHECK(opener.hasActiveFocus());
  }
}

TEST_CASE("A second click turns a menu round from where it is",
          "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, menu_over_button));
  ManualAnimation clock;
  let_move(harness);
  QObject& menu = *popup_named(harness, "menu");
  const QQuickItem& opener = *item_named(harness, "opener");

  SECTION("on its way in it closes, and is drawn no more than it was") {
    harness.click(opener);
    REQUIRE(clock.pass_until([&] { return opacity_of(menu) > 0.1; }));
    const double reached = opacity_of(menu);
    toggle(menu);
    CHECK_FALSE(menu.property("visible").toBool());
    REQUIRE(leaving(harness) != nullptr);
    CHECK(leaving(harness)->property("faceOpacity").toDouble() == reached);
  }

  SECTION("on its way out it opens, no less than it still was") {
    harness.click(opener);
    REQUIRE(clock.pass_until([&] { return opacity_of(menu) == 1.0; }));
    toggle(menu);
    REQUIRE(leaving(harness) != nullptr);
    REQUIRE(clock.pass_until([&] {
      return leaving(harness)->property("remaining").toDouble() < 1.0;
    }));
    const double left = leaving(harness)->property("remaining").toDouble();
    toggle(menu);
    CHECK(is_open(menu));
    CHECK(opacity_of(menu) == left);
    CHECK(motion_of(menu).property("arrived").toDouble() > 0.0);
    // Two never show.
    CHECK(wait_until_nothing_leaves(clock, harness));
    CHECK(is_open(menu));
    CHECK(clock.pass_until([&] { return opacity_of(menu) == 1.0; }));
    // Still in the window, once the picture has let go of it.
    const QQuickItem& row = *container_item(menu, 1);
    CHECK(row.window() == &harness.window());
    harness.click(row);
    CHECK(menu.property("triggered").toInt() == 2);
  }
}

TEST_CASE("A closed menu takes no click, not even while it fades",
          "[ui][motion]") {
  QuickHarness harness;
  const QObject& root = *load_controls(harness, menu_over_button);
  ManualAnimation clock;
  let_move(harness);
  QObject& menu = *popup_named(harness, "menu");
  const QQuickItem& opener = *item_named(harness, "opener");
  harness.click(opener);
  const QQuickItem& row = *container_item(menu, 1);
  const QPointF at = row.mapToScene(QPointF{row.width() / 2, row.height() / 2});
  toggle(menu);
  REQUIRE(leaving(harness) != nullptr);
  harness.click(at);
  CHECK(clicks(root) == 1);
  CHECK(menu.property("triggered").toInt() == 0);
  REQUIRE(wait_until_nothing_leaves(clock, harness));
  harness.click(at);
  CHECK(clicks(root) == 2);
}

TEST_CASE("A submenu grows out of its row, from the side", "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, menu_over_button));
  const ManualAnimation clock;
  let_move(harness);
  QObject& menu = *popup_named(harness, "menu");
  harness.click(*item_named(harness, "opener"));
  harness.click(*container_item(menu, 2));
  const QObject& more = *popup_named(harness, "more");
  REQUIRE(is_open(more));
  CHECK(motion_of(more).property("away").toPointF() == QPointF{-8.0, 0.0});
}

TEST_CASE("A dialog grows about its center as its scrim comes",
          "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, dialog_from_button,
                                  {.width = 600, .height = 400}));
  ManualAnimation clock;
  let_move(harness);
  QObject& dialog = *popup_named(harness, "dialog");
  QQuickItem& opener = *item_named(harness, "opener");
  opener.forceActiveFocus();
  REQUIRE(QMetaObject::invokeMethod(&dialog, "open"));
  CHECK(is_open(dialog));
  CHECK(dialog.property("activeFocus").toBool());
  CHECK(motion_of(dialog).property("origin").toPointF() ==
        QPointF{100.0, 50.0});
  const QQuickItem& scrim = *item_named(harness, "scrim");
  const float whole = token_color(harness, "scrim").alphaF();
  CHECK(color_of(scrim).alphaF() < whole);
  // It takes the clicks meant for what it covers from the first frame.
  harness.click(opener);
  CHECK(is_open(dialog));
  CHECK(clock.pass_until([&] { return color_of(scrim).alphaF() == whole; }));

  REQUIRE(QMetaObject::invokeMethod(&dialog, "close"));
  CHECK_FALSE(dialog.property("visible").toBool());
  CHECK(opener.hasActiveFocus());
  REQUIRE(leaving(harness) != nullptr);
  CHECK(leaving(harness)->property("scrim").value<QColor>().alphaF() == whole);
  CHECK(wait_until_nothing_leaves(clock, harness));
}

TEST_CASE("The drawer grows from its button and folds back", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  QQuickItem* const drawer = item_named(harness, "drawer");
  const QQuickItem* const panel = item_named(harness, "sidePanel");
  QQuickItem* const data = item_named(harness, "dataButton");
  data->forceActiveFocus(Qt::TabFocusReason);
  const auto& layout = *rig.shell().property("mapLayout").value<QObject*>();
  const double closed = drawer->width();
  const double open = token(harness, "sidePanelWidth").toDouble();
  // Whole and inside the card in every frame, with the focus throughout.
  const auto data_stays = [&] {
    return data->isVisible() and data->opacity() == 1.0 and
           data->hasActiveFocus() and
           scene_rect(*drawer).contains(scene_rect(*data));
  };
  mov::app::SidePanelState& state = *rig.state().sidePanel();
  state.setOpen(true);
  // Open at once for the focus and for what stands beside it.
  CHECK(panel->isVisible());
  CHECK(layout.property("drawerRight").toDouble() == drawer->x() + open);
  CHECK(accessible_description(*data) == QStringLiteral("expanded"));
  CHECK(drawer->width() < open);
  // The page has its final size all along.
  CHECK(panel->width() == token(harness, "sidePanelWidth").toDouble());

  SECTION("open, the page is in its place") {
    REQUIRE(clock.pass_until([&] {
      CHECK(data_stays());
      return drawer->width() == open and panel->opacity() == 1.0;
    }));
    CHECK(drawer->y() + drawer->height() ==
          layout.property("aboveControls").toDouble());
    CHECK(panel->x() == 0.0);
    state.setOpen(false);
    CHECK(layout.property("drawerRight").toDouble() == drawer->x() + closed);
    CHECK(clock.pass_until([&] {
      CHECK(data_stays());
      return drawer->width() == closed and not panel->isVisible();
    }));
  }

  SECTION("a second click turns it round from where it is") {
    REQUIRE(clock.pass_until([&] { return drawer->width() > closed + 20.0; }));
    const double reached = drawer->width();
    state.setOpen(false);
    CHECK(drawer->width() == reached);
    CHECK(clock.pass_until([&] { return drawer->width() == closed; }));
    CHECK_FALSE(panel->isVisible());
  }
}

TEST_CASE("Toasts rise, move up for the next and sink", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  mov::app::NotificationListModel& model = *rig.state().notifications();
  QQuickItem* const area = item_named(harness, "toastArea");
  const auto toasts = [area] {
    QList<QQuickItem*> found = area->childItems();
    found.removeIf([](const QQuickItem* item) {
      return not item->property("title").isValid();
    });
    return found;
  };
  model.post(toast("First"));
  REQUIRE(toasts().size() == 1);
  QQuickItem* const first = toasts().front();
  CHECK(first->opacity() < 1.0);
  CHECK(first->property("lower").toDouble() > 0.0);
  const auto at_rest = [](const QQuickItem* item) {
    return item->opacity() == 1.0 and item->property("lower").toDouble() == 0.0;
  };
  REQUIRE(clock.pass_until([&] { return at_rest(first); }));

  // The one above starts from where it was.
  model.post(toast("Second"));
  REQUIRE(toasts().size() == 2);
  QQuickItem* const second = toasts().back();
  CHECK(first->property("lower").toDouble() ==
        second->height() + token(harness, "space2").toDouble());
  REQUIRE(clock.pass_until([&] { return at_rest(first) and at_rest(second); }));

  // Gone from the model and from screen readers at once; its picture sinks.
  const QSizeF size = second->size();
  model.dismiss(1);
  REQUIRE(leaving(harness) != nullptr);
  CHECK(leaving(harness)->property("face").value<QQuickItem*>()->size() ==
        size);
  CHECK(leaving(harness)->property("drift").toPointF() == QPointF{0.0, 8.0});
  CHECK_FALSE(harness.accessibility_tree().contains(QStringLiteral("Second")));
  CHECK(first->property("lower").toDouble() < 0.0);
  CHECK(clock.pass_until([&] { return at_rest(first); }));
  CHECK(wait_until_nothing_leaves(clock, harness));
}

TEST_CASE("Details slides in where nothing showed, and out", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  QQuickItem* const card = item_named(harness, "detailsFrame");
  const double home = card->x();
  select_a_station(rig);
  CHECK(card->isVisible());
  CHECK(card->opacity() < 1.0);
  CHECK(drawn_at(*card).x() > home);
  // Not only where it is drawn: Qt's transforms are floats, in which the last
  // two milliseconds of the way are none.
  const QObject& motion = card_motion_of(rig, *card);
  REQUIRE(clock.pass_until([&] {
    return card->opacity() == 1.0 and
           motion.property("arrived").toDouble() == 1.0;
  }));
  CHECK(drawn_at(*card).x() == home);

  const QRectF stood{card->position(), card->size()};
  rig.state().selection()->clear();
  CHECK_FALSE(card->isVisible());
  REQUIRE(leaving(harness) != nullptr);
  // An empty card where it was, though its content went first.
  CHECK(leaving(harness)->property("place").toRectF() == stood);
  CHECK(leaving(harness)->property("face").value<QQuickItem*>() != card);
  CHECK(leaving(harness)->property("drift").toPointF() == QPointF{24.0, 0.0});
  CHECK(wait_until_nothing_leaves(clock, harness));
}

TEST_CASE("The first-run card rises and fades", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  QQuickItem* const card = item_named(harness, "firstRunCard");
  REQUIRE(card->isVisible());
  rig.state().firstRun()->dismiss();
  CHECK_FALSE(card->isVisible());
  REQUIRE(leaving(harness) != nullptr);
  CHECK(leaving(harness)->property("drift").toPointF() == QPointF{0.0, 0.0});
  REQUIRE(wait_until_nothing_leaves(clock, harness));

  // Again, on Help.
  const double home = card->y();
  REQUIRE(rig.shell().setProperty("firstRunCardRequested", true));
  CHECK(card->isVisible());
  CHECK(card->opacity() < 1.0);
  CHECK(drawn_at(*card).y() == home + 8.0);
  CHECK(clock.pass_until(
      [&] { return card->opacity() == 1.0 and drawn_at(*card).y() == home; }));
}

TEST_CASE("The drop overlay fades, but not after a drop", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  const QQuickItem& overlay = *item_named(harness, "dropOverlay");
  QMimeData mime;
  mime.setUrls({QUrl::fromLocalFile(QString::fromStdString(
      fixture("io/imeds/msl_small.imeds").generic_string()))});
  const QPoint at{700, 450};
  const auto drag_in = [&] {
    CHECK(QWindowSystemInterface::handleDrag(&harness.window(), &mime, at,
                                             Qt::CopyAction, Qt::LeftButton,
                                             Qt::NoModifier)
              .isAccepted());
    CHECK(overlay.opacity() < 1.0);
    CHECK(clock.pass_until([&] { return overlay.opacity() == 1.0; }));
  };
  drag_in();
  static_cast<void>(QWindowSystemInterface::handleDrag(
      &harness.window(), nullptr, QPoint{}, Qt::IgnoreAction, Qt::NoButton,
      Qt::NoModifier));
  CHECK(overlay.isVisible());
  CHECK(clock.pass_until([&] { return not overlay.isVisible(); }));

  drag_in();
  CHECK(QWindowSystemInterface::handleDrop(&harness.window(), &mime, at,
                                           Qt::CopyAction, Qt::LeftButton,
                                           Qt::NoModifier)
            .isAccepted());
  CHECK_FALSE(overlay.isVisible());
}

TEST_CASE("A row fades in, and out before it is removed", "[ui][motion]") {
  QuickHarness harness;
  QObject& root = require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer
Item {
  id: row
  objectName: "row"
  property int removals: 0
  width: 200
  height: 40
  function remove() { motion.remove(); }
  RowMotion {
    id: motion
    item: row
    onRemoved: row.removals += 1
  }
}
)"));
  REQUIRE(harness.show());
  ManualAnimation clock;
  const auto remove = [&] {
    REQUIRE(QMetaObject::invokeMethod(&root, "remove"));
  };
  const auto removals = [&] { return root.property("removals").toInt(); };

  SECTION("without motion it goes at once") {
    remove();
    CHECK(removals() == 1);
  }
  SECTION("it goes once it has faded") {
    let_move(harness);
    remove();
    CHECK(removals() == 0);
    REQUIRE(clock.pass_until([&] { return removals() == 1; }));
    CHECK(item_named(harness, "row")->opacity() == 0.0);
  }
  SECTION("asked again meanwhile, it goes at once, and once") {
    let_move(harness);
    remove();
    remove();
    CHECK(removals() == 1);
    clock.pass(300ms);
    CHECK(removals() == 1);
  }
}

TEST_CASE("A project's row fades in, and out on Remove", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  rig.state().sidePanel()->setOpen(true);
  ManualAnimation clock;
  let_move(harness);
  rig.state().addData()->addFiles({QUrl::fromLocalFile(QString::fromStdString(
      fixture("io/imeds/msl_small.imeds").generic_string()))});
  const auto row = [&] { return harness.find(QStringLiteral("projectRow0")); };
  REQUIRE(drive_until([&] { return row() != nullptr; }, 30s));
  CHECK(row()->opacity() < 1.0);
  REQUIRE(clock.pass_until([&] { return row()->opacity() == 1.0; }));

  // As the menu's Remove does.
  auto* const menu = row()->findChild<QObject*>("projectMenu");
  REQUIRE(menu != nullptr);
  REQUIRE(QMetaObject::invokeMethod(menu, "removeRequested"));
  CHECK(rig.state().projectLayers()->count() == 1);
  CHECK(clock.pass_until(
      [&] { return rig.state().projectLayers()->count() == 0; }));
}

TEST_CASE("A tooltip fades in and goes at once", "[ui][motion]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Rectangle {
    x: 150
    y: 100
    width: 80
    height: 30
    ToolTip { objectName: "tip"; text: "Water level" }
  }
)"));
  ManualAnimation clock;
  let_move(harness);
  QObject& tip = *popup_named(harness, "tip");
  REQUIRE(tip.setProperty("delay", 0));
  REQUIRE(tip.setProperty("visible", true));
  CHECK(opacity_of(tip) < 1.0);
  REQUIRE(clock.pass_until([&] { return is_open(tip); }));
  CHECK(opacity_of(tip) == 1.0);
  REQUIRE(tip.setProperty("visible", false));
  CHECK_FALSE(tip.property("visible").toBool());
  CHECK(leaving(harness) == nullptr);
}

// The picture is taken in the frame after the popup closed, when nothing in it
// is visible: a layout that asks an item's `visible` has moved by then.
TEST_CASE("A popup keeps its layout as it closes", "[ui][motion]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  ManualAnimation clock;
  let_move(harness);
  int seen = 0;
  std::ranges::for_each(moving_popups(rig), [&](QObject* popup) {
    INFO(popup->metaObject()->className()
         << " " << popup->objectName().toStdString());
    REQUIRE(QMetaObject::invokeMethod(popup, "open"));
    static_cast<void>(harness.window().grabWindow());
    // A field's list in a dialog that is closed does not open.
    if (not popup->property("visible").toBool()) {
      return;
    }
    ++seen;
    const auto& face = *motion_of(*popup).property("face").value<QQuickItem*>();
    // Only what shows: a hidden layout may settle later.
    auto before = places_in(face);
    std::erase_if(before,
                  [](const auto& at) { return not at.first->isVisible(); });
    REQUIRE(QMetaObject::invokeMethod(popup, "close"));
    REQUIRE(leaving(harness) != nullptr);
    static_cast<void>(harness.window().grabWindow());
    const auto after = places_in(face);
    const auto moved = std::ranges::find_if(after, [&before](const auto& now) {
      const auto was = before.find(now.first);
      return was != before.end() and was->second != now.second;
    });
    if (moved != after.end()) {
      const QRectF& was = before.at(moved->first);
      const QRectF& now = moved->second;
      FAIL_CHECK(moved->first->metaObject()->className()
                 << " " << moved->first->objectName().toStdString()
                 << " was at " << was.x() << "," << was.y() << ", "
                 << was.width() << " x " << was.height() << ", is at "
                 << now.x() << "," << now.y() << ", " << now.width() << " x "
                 << now.height());
    }
    REQUIRE(wait_until_nothing_leaves(clock, harness));
  });
  // The dialogs and the menus of the top row and the map, at least.
  CHECK(seen >= 8);
}
