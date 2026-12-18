// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The toast area (src/ui/qml/ToastArea.qml; docs/gui-design.md §4.6,
// §6.6): a NotificationListModel's rows as house Toasts that act and
// dismiss through the model, each announced once, the focus given back
// when a toast that holds it leaves, and the widest toast inside the
// narrowest window.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

#include "control_checklist.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/refresh_toasts.hpp"
#include "mov/app/toast.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using Kind = mov::app::Toast::Kind;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

/// The area at the bottom center of a window, as the Shell places it,
/// with a button before it (the focus's owner before a toast takes it) and
/// `fallback`, the map's stand-in.
QByteArray area_in_window(int width, int height) {
  return QByteArray{R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    required property NotificationListModel notifications
    width: )"} +
         QByteArray::number(width) +
         "\n    height: " + QByteArray::number(height) + R"(
    Item {
        id: fallback
        objectName: "fallback"
    }
    Button {
        objectName: "before"
        text: "Before"
    }
    ToastArea {
        objectName: "toastArea"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        notifications: root.notifications
        focusFallback: fallback
    }
}
)";
}

/// Loads area_in_window over `model`, shows it and returns the root.
QObject& load_area(QuickHarness& harness,
                   mov::app::NotificationListModel& model, int width = 800,
                   int height = 400) {
  QObject& root = require_loaded(harness.load_source(
      area_in_window(width, height),
      {{QStringLiteral("notifications"),
        QVariant::fromValue(static_cast<QObject*>(&model))}}));
  REQUIRE(harness.show());
  return root;
}

/// The Toasts the area shows, top to bottom: the delegates its Repeater
/// made, which are the area's child items.
std::vector<QQuickItem*> toasts_in(const QuickHarness& harness) {
  const QQuickItem* const area = item_named(harness, "toastArea");
  std::vector<QQuickItem*> toasts;
  for (QQuickItem* const child : area->childItems()) {
    if (child->property("title").isValid()) {
      toasts.push_back(child);
    }
  }
  return toasts;
}

/// The item named `name` in the Toast's visual tree: its buttons are a
/// Repeater's delegates, which are not its QObject children.
QQuickItem* find_in(const QQuickItem& item, const QString& name) {
  for (QQuickItem* const child : item.childItems()) {
    if (child->objectName() == name) {
      return child;
    }
    if (QQuickItem* const found = find_in(*child, name)) {
      return found;
    }
  }
  return nullptr;
}

QQuickItem* in_toast(const QQuickItem& toast, const char* name) {
  QQuickItem* const item = find_in(toast, QString::fromLatin1(name));
  INFO("item " << name);
  REQUIRE(item != nullptr);
  return item;
}

mov::app::Toast plain_toast(Kind kind, const char* title) {
  return mov::app::Toast{.kind = kind,
                         .message = {.title = QString::fromLatin1(title),
                                     .body = {},
                                     .details = {}},
                         .origin = std::nullopt};
}

/// Records the actions it is asked to take.
class RecordingSource final : public mov::app::ToastSource {
 public:
  struct Acted {
    mov::app::ActionId id;
    mov::app::RequestGeneration generation;
  };
  void act(mov::app::ActionId id,
           mov::app::RequestGeneration generation) override {
    acted.push_back({.id = id, .generation = generation});
  }
  std::vector<Acted> acted;
};

}  // namespace

TEST_CASE(
    "A NotificationListModel's toasts show as Toasts that act and dismiss",
    "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  model.post(mov::app::Toast{
      .kind = Kind::warning,
      .message = {.title = QStringLiteral("Settings reset"),
                  .body = QStringLiteral("Two values were not valid."),
                  .details = QStringLiteral("units/system\nmap/zoom")},
      .origin = std::nullopt});
  model.post(mov::app::Toast{
      .kind = Kind::error,
      .message = {.title = QStringLiteral("Refresh failed"),
                  .body = QStringLiteral("NOAA did not answer."),
                  .details = {}},
      .origin =
          mov::app::ToastOrigin{.source = &source,
                                .generation = mov::app::RequestGeneration{7},
                                .actions = {{.label = QStringLiteral("Retry"),
                                             .id = mov::app::ActionId{3}}}}});
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Before\"\n"
        "  AlertMessage \"Settings reset\"\n"
        "    Button \"Details\"\n"
        "    Button \"Close\"\n"
        "  AlertMessage \"Refresh failed\"\n"
        "    Button \"Retry\"\n"
        "    Button \"Close\"\n");
  // The model's kinds reach the Toasts as they are.
  const std::vector<QQuickItem*> toasts = toasts_in(harness);
  REQUIRE(toasts.size() == 2);
  CHECK(in_toast(*toasts[0], "kindIcon")->property("text").toString() ==
        icon_glyph(harness, "warning"));
  CHECK(in_toast(*toasts[1], "kindIcon")->property("text").toString() ==
        icon_glyph(harness, "error"));

  // Retry acts through the model: the toast goes, the source hears.
  harness.click(*in_toast(*toasts[1], "action0"));
  REQUIRE(source.acted.size() == 1);
  CHECK(source.acted[0].id.value == 3);
  CHECK(source.acted[0].generation.value == 7);
  CHECK(model.rowCount({}) == 1);

  // Close dismisses the other.
  harness.click(*in_toast(*toasts[0], "closeButton"));
  CHECK(model.rowCount({}) == 0);
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Before\"\n");
}

// What G6's catalog refresh posts (mov/app/refresh_toasts.hpp): a success
// and a stalled refresh, a long title and a body of two sentences. Fit:
// each title shows whole, and each toast fits an 800 px window.
TEST_CASE("The catalog refresh's toasts show whole titles in 800 px",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  QuickHarness harness;
  const QObject& root = load_area(harness, model);
  for (const mov::app::RefreshOutcome& outcome :
       {mov::app::RefreshOutcome{mov::app::RefreshAccepted{
            .stations = 17204, .previous = 17198, .write_error = {}}},
        mov::app::RefreshOutcome{mov::app::RefreshStalled{}}}) {
    if (std::optional<mov::app::Toast> toast =
            mov::app::refresh_toast("USGS", outcome)) {
      model.post(*std::move(toast));
    } else {
      FAIL("no toast for a refresh outcome that shows one");
    }
  }
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Before\"\n"
        "  AlertMessage \"The USGS station list was updated\"\n"
        "    Button \"Close\"\n"
        "  AlertMessage \"The USGS station list was not updated\"\n"
        "    Button \"Close\"\n");
  const std::vector<QQuickItem*> toasts = toasts_in(harness);
  REQUIRE(toasts.size() == 2);
  const double window_width = root.property("width").toDouble();
  REQUIRE(window_width == 800.0);
  for (const QQuickItem* const toast : toasts) {
    const QString title = toast->property("title").toString();
    INFO("toast " << title.toStdString());
    CHECK_FALSE(text_item(*toast, title)->property("truncated").toBool());
    CHECK(toast->width() <= window_width);
  }
  CHECK(in_toast(*toasts[0], "kindIcon")->property("text").toString() ==
        icon_glyph(harness, "check_circle"));
  CHECK(in_toast(*toasts[1], "kindIcon")->property("text").toString() ==
        icon_glyph(harness, "warning"));
}

// A Toast announces itself when it is made (docs/gui-design.md §6.4): the
// area must not remake the Toasts already on screen when a row comes or
// goes.
TEST_CASE("A new toast is announced; the toasts on screen are not again",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  const Announcements announcements;
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  model.post(plain_toast(Kind::info, "Catalog updated"));
  const QQuickItem* const first = toasts_in(harness).at(0);
  model.post(plain_toast(Kind::error, "Write failed"));
  model.post(plain_toast(Kind::success, "Added 3 files"));
  // A row leaving keeps the others too.
  model.dismiss(1);
  CHECK(toasts_in(harness).at(0) == first);

  std::vector<QString> heard;
  std::ranges::transform(announcements.heard(), std::back_inserter(heard),
                         &Announcements::Heard::message);
  CHECK(heard == std::vector<QString>{QStringLiteral("Catalog updated"),
                                      QStringLiteral("Write failed"),
                                      QStringLiteral("Added 3 files")});
}

TEST_CASE("A dismissed toast gives the focus back to the item that had it",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  QQuickItem* const before = item_named(harness, "before");
  model.post(plain_toast(Kind::error, "Write failed"));

  SECTION("from the keyboard, with the focus ring") {
    tab(harness);
    REQUIRE(before->hasActiveFocus());
    tab(harness);  // the toast's Close button
    REQUIRE(
        in_toast(*toasts_in(harness).at(0), "closeButton")->hasActiveFocus());
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
    CHECK(before->property("visualFocus").toBool());
  }

  SECTION("by a click, without the ring") {
    harness.click(*before);
    REQUIRE(before->hasActiveFocus());
    harness.click(*in_toast(*toasts_in(harness).at(0), "closeButton"));
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
    CHECK_FALSE(before->property("visualFocus").toBool());
  }
}

TEST_CASE("A toast that expires while focused gives the focus back",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  QQuickItem* const before = item_named(harness, "before");
  model.post(plain_toast(Kind::info, "Catalog updated"));
  tab(harness);
  tab(harness);
  REQUIRE(in_toast(*toasts_in(harness).at(0), "closeButton")->hasActiveFocus());
  time.advance(mov::app::NotificationListModel::lifetime);
  CHECK(model.rowCount({}) == 0);
  CHECK(before->hasActiveFocus());
}

TEST_CASE("With no item to go back to, a toast's focus goes to the fallback",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  const QQuickItem* const fallback = item_named(harness, "fallback");
  model.post(plain_toast(Kind::error, "Write failed"));

  SECTION("nothing had the focus") {
    harness.click(*in_toast(*toasts_in(harness).at(0), "closeButton"));
  }

  SECTION("the item that had it is hidden") {
    QQuickItem* const before = item_named(harness, "before");
    harness.click(*before);
    REQUIRE(before->hasActiveFocus());
    before->setVisible(false);
    harness.click(*in_toast(*toasts_in(harness).at(0), "closeButton"));
  }

  CHECK(model.rowCount({}) == 0);
  CHECK(fallback->hasActiveFocus());
}

// docs/gui-design.md §6.4 left open whether a toast may be narrower than
// its content; the window's minimum width settles it: the widest toast
// fits the narrowest window, with the shell's margins.
TEST_CASE("The widest toast fits the narrowest window", "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  QuickHarness probe;
  static_cast<void>(require_loaded(probe.load_source(
      QByteArray{design_imports} + "Item { width: 10; height: 10 }")));
  const int minimum = token(probe, "windowMinimumWidth").toInt();
  const double margin = token(probe, "space4").toDouble();
  QuickHarness harness;
  const QObject& root = load_area(harness, model, minimum, 400);
  model.post(mov::app::Toast{
      .kind = Kind::error,
      .message =
          {.title = QStringLiteral("The NOAA CO-OPS station list could not be "
                                   "refreshed from the server"),
           .body = QStringLiteral(
               "The server answered with a page that is not a station "
               "list. The list you have is kept, and the next start tries "
               "again."),
           .details = QStringLiteral("HTTP 502 Bad Gateway")},
      .origin = mov::app::ToastOrigin{
          .source = &source,
          .generation = mov::app::RequestGeneration{1},
          .actions = {
              {.label = QStringLiteral("Retry"), .id = mov::app::ActionId{1}},
              {.label = QStringLiteral("Open log"),
               .id = mov::app::ActionId{2}}}}});
  const QQuickItem* const toast = toasts_in(harness).at(0);
  INFO("toast " << toast->width() << " px in a " << minimum << " px window");
  CHECK(toast->width() + 2 * margin <= root.property("width").toDouble());
  // It is the widest kind: about 1020 px.
  CHECK(toast->width() > 900.0);
}
