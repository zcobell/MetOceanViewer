// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Toast (src/ui/qml/design/Toast.qml; docs/gui-design.md §4.6,
// §6.4): the checklist, its announcement, its kinds in both themes and its
// details. The toast area's tests, over a NotificationListModel, are in
// test_toast_area.cpp.

#include <QAccessible>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <vector>

#include "control_checklist.hpp"
#include "mov/app/toast.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using Kind = mov::app::Toast::Kind;

namespace {

// An error with two actions and details; `last` records the last action
// asked for, `dismissals` the requests to dismiss it.
const QByteArray error_toast = R"(
  property int last: -1
  property int dismissals: 0
  Toast {
    objectName: "toast"
    kind: Toast.Error
    title: "<b>USGS 07374525 failed</b>"
    body: "Request timed out."
    details: "HTTP 504"
    actions: ["Retry", "Open log"]
    onActionRequested: index => { parent.last = index; parent.clicks += 1 }
    onDismissRequested: parent.dismissals += 1
  }
)";

/// Loads error_toast in a window wide enough for it; returns the root.
QObject* load_error_toast(QuickHarness& harness) {
  return load_controls(harness, error_toast, {.width = 800});
}

QQuickItem* toast_named(const QuickHarness& harness) {
  return item_named(harness, "toast");
}

}  // namespace

TEST_CASE("Toast is an AlertMessage named by its title, its buttons inside",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  AlertMessage \"<b>USGS 07374525 failed</b>\"\n"
        "    Button \"Retry\"\n"
        "    Button \"Open log\"\n"
        "    Button \"Details\"\n"
        "    Button \"Close\"\n");
  CHECK(accessible_description(*toast_named(harness)) ==
        QStringLiteral("Request timed out."));
}

TEST_CASE("Toast needs a title", "[ui][controls]") {
  check_requires("Toast {}", "title");
}

TEST_CASE("A new Toast is announced, an error assertively", "[ui][controls]") {
  const Announcements announcements;
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Column {
    Toast { kind: Toast.Info; title: "Catalog updated" }
    Toast { kind: Toast.Success; title: "Added 3 files"; body: "IMEDS, netCDF" }
    Toast { kind: Toast.Warning; title: "Settings reset" }
    Toast { kind: Toast.Error; title: "Write failed"; body: "Disk full." }
  }
)",
                                  {.width = 800, .height = 400}));
  using enum QAccessible::AnnouncementPoliteness;
  // QML completes siblings in no promised order: each is looked up.
  const std::vector<Announcements::Heard>& heard = announcements.heard();
  CHECK(heard.size() == 4);
  const auto politeness_of = [&heard](const char* message) {
    const auto it = std::ranges::find(heard, QString::fromLatin1(message),
                                      &Announcements::Heard::message);
    INFO("announcement " << message);
    REQUIRE(it != heard.end());
    return it->politeness;
  };
  CHECK(politeness_of("Catalog updated") == Polite);
  CHECK(politeness_of("Added 3 files. IMEDS, netCDF") == Polite);
  CHECK(politeness_of("Settings reset") == Polite);
  CHECK(politeness_of("Write failed. Disk full.") == Assertive);
}

TEST_CASE("Toast shows its kind's icon in its color, in both themes",
          "[ui][controls]") {
  struct Case {
    const char* kind;
    const char* icon;
    const char* color;
  };
  for (const Case& c :
       {Case{.kind = "Info", .icon = "info", .color = "textAccent"},
        Case{.kind = "Success", .icon = "check_circle", .color = "positive"},
        Case{.kind = "Warning", .icon = "warning", .color = "warning"},
        Case{.kind = "Error", .icon = "error", .color = "danger"}}) {
    INFO("kind " << c.kind);
    QuickHarness harness;
    static_cast<void>(load_controls(
        harness, QByteArray{"Toast { objectName: \"toast\"; kind: Toast."} +
                     c.kind + "; title: \"Done\" }"));
    const QQuickItem* const icon = item_in(*toast_named(harness), "kindIcon");
    CHECK(icon->property("glyph").toString() == icon_glyph(harness, c.icon));
    for (const bool dark : {false, true}) {
      INFO((dark ? "dark" : "light"));
      set_token_input(harness, "dark", dark);
      CHECK(color_of(*icon) == token_color(harness, c.color));
    }
  }
}

TEST_CASE("A Toast of no known kind is drawn as Info", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(
      harness, R"(Toast { objectName: "toast"; kind: 9; title: "Done" })"));
  const QQuickItem* const icon = item_in(*toast_named(harness), "kindIcon");
  CHECK(icon->property("glyph").toString() == icon_glyph(harness, "info"));
  CHECK(color_of(*icon) == token_color(harness, "textAccent"));
}

TEST_CASE("A Toast is a pill Tokens.toastHeight high", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  const QQuickItem* const toast = toast_named(harness);
  const double height = token(harness, "toastHeight").toDouble();
  CHECK(toast->height() == height);
  CHECK(face_of(*toast)->property("radius").toDouble() == height / 2);
}

TEST_CASE("Toast takes its surface from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  const QQuickItem* const face = face_of(*toast_named(harness));
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surface"));
    CHECK(border_of(*face)->property("color") ==
          token_color(harness, "outline"));
  }
}

TEST_CASE("Toast's title and body take their text colors, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  const QQuickItem* const toast = toast_named(harness);
  const QQuickItem* const title =
      text_item(*toast, QStringLiteral("<b>USGS 07374525 failed</b>"));
  const QQuickItem* const body =
      text_item(*toast, QStringLiteral("Request timed out."));
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*title) == token_color(harness, "textPrimary"));
    CHECK(color_of(*body) == token_color(harness, "textSecondary"));
  }
}

TEST_CASE("Toast's outline thickens in high contrast", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  check_outline_thickens(harness, *face_of(*toast_named(harness)));
}

TEST_CASE(
    "Tab reaches a Toast's buttons in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  check_tab_order_and_ring(harness, *item_named(harness, "action0"),
                           *item_named(harness, "action1"));
}

TEST_CASE("A Toast's action buttons ask for their action", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_error_toast(harness);
  tab(harness);
  press_space_and_enter(harness, *root);
  CHECK(root->property("last").toInt() == 0);
  tab(harness);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(root->property("last").toInt() == 1);
  CHECK(root->property("dismissals").toInt() == 0);
}

TEST_CASE("Close and Escape ask to dismiss a Toast", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_error_toast(harness);
  const QQuickItem* const toast = toast_named(harness);
  harness.click(*item_in(*toast, "closeButton"));
  CHECK(root->property("dismissals").toInt() == 1);
  tab(harness);  // on Retry
  harness.press_key(Qt::Key_Escape);
  CHECK(root->property("dismissals").toInt() == 2);
  CHECK(clicks(*root) == 0);
}

TEST_CASE("A Toast's Details button shows and hides its details",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_error_toast(harness));
  QQuickItem* const toast = toast_named(harness);
  QQuickItem* const button = item_in(*toast, "detailsButton");
  const QQuickItem* const details = item_in(*toast, "detailsText");
  const double collapsed = toast->height();
  CHECK_FALSE(details->isVisible());
  harness.click(*button);
  CHECK(details->isVisible());
  CHECK(details->property("text").toString() == QStringLiteral("HTTP 504"));
  // The column lays out at the next polish.
  CHECK(drive_until([toast, collapsed] { return toast->height() > collapsed; },
                    std::chrono::seconds{5}));
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("Button \"Details\" focused checked")));
  harness.click(*button);
  CHECK_FALSE(details->isVisible());
  CHECK(drive_until([toast, collapsed] { return toast->height() == collapsed; },
                    std::chrono::seconds{5}));
  // Set from outside, `expanded` moves the button too.
  REQUIRE(toast->setProperty("expanded", true));
  CHECK(button->property("checked").toBool());
}

TEST_CASE("A Toast without details or actions has only its Close button",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(
      harness, R"(Toast { objectName: "toast"; title: "Saved" })"));
  const QQuickItem* const toast = toast_named(harness);
  CHECK_FALSE(item_in(*toast, "detailsButton")->isVisible());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  AlertMessage \"Saved\"\n"
        "    Button \"Close\"\n");
}

TEST_CASE("A long Toast body wraps at Tokens.toastTextMaxWidth",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Toast {
    objectName: "toast"
    title: "Refresh failed"
    body: "The station list could not be read because the server answered with a page that is not a station list at all."
  }
)",
                                  {.width = 900}));
  const QQuickItem* const toast = toast_named(harness);
  const QQuickItem* const body =
      text_item(*toast, toast->property("body").toString());
  CHECK(body->width() == token(harness, "toastTextMaxWidth").toDouble());
  CHECK(body->property("lineCount").toInt() > 1);
  CHECK(toast->height() >= token(harness, "toastHeight").toDouble());
}

TEST_CASE("A capped Toast gives up its body's width first", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Toast {
    objectName: "toast"
    title: "The station list could not be refreshed from the server"
    body: "The server answered with a page that is not a station list at all."
    actions: ["Retry"]
    maximumWidth: 700
  }
)",
                                  {.width = 900}));
  QQuickItem* const toast = toast_named(harness);
  CHECK(toast->width() <= 700.0);
  const QQuickItem* const body =
      text_item(*toast, toast->property("body").toString());
  CHECK(body->property("lineCount").toInt() > 1);
  // The buttons stay inside it.
  const QQuickItem* const close = item_in(*toast, "closeButton");
  CHECK(close->mapToItem(toast, QPointF{close->width(), 0.0}).x() <=
        toast->width());

  SECTION("narrower still, its buttons go under the text") {
    REQUIRE(toast->setProperty("maximumWidth", 400.0));
    const QQuickItem* const title =
        text_item(*toast, toast->property("title").toString());
    CHECK(drive_until([toast] { return toast->width() <= 400.0; },
                      std::chrono::seconds{5}));
    CHECK_FALSE(title->property("truncated").toBool());
    CHECK(close->mapToItem(toast, QPointF{0.0, 0.0}).y() >=
          body->mapToItem(toast, QPointF{0.0, body->height()}).y());
    CHECK(close->mapToItem(toast, QPointF{close->width(), 0.0}).x() <=
          toast->width());
  }
  SECTION("narrower still and with no actions, its body goes under the title") {
    REQUIRE(toast->setProperty("actions", QStringList{}));
    REQUIRE(toast->setProperty("maximumWidth", 400.0));
    const QQuickItem* const title =
        text_item(*toast, toast->property("title").toString());
    const auto left = [toast](const QQuickItem& item) {
      return item.mapToItem(toast, QPointF{0.0, 0.0}).x();
    };
    CHECK(drive_until([toast] { return toast->width() <= 400.0; },
                      std::chrono::seconds{5}));
    CHECK(left(*body) == left(*title));
    CHECK(body->mapToItem(toast, QPointF{0.0, 0.0}).y() >=
          title->mapToItem(toast, QPointF{0.0, title->height()}).y());
    CHECK(body->mapToItem(toast, QPointF{0.0, body->height()}).y() <=
          toast->height());
    // Close stays beside the text, which gives it its room.
    CHECK(left(*close) >= left(*body) + body->width());
    CHECK(left(*close) >= left(*title) + title->width());
    CHECK(left(*close) + close->width() <= toast->width());
  }
}

// Beside the card too: a network's name is not cut for its body's sake.
TEST_CASE("A narrow Toast with no actions shows its whole title",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Toast {
    objectName: "toast"
    title: "USGS stations updated"
    body: "17,204 stations, 6 more than before."
    maximumWidth: 342
  }
)",
                                  {.width = 900}));
  const QQuickItem* const toast = toast_named(harness);
  const QQuickItem* const title =
      text_item(*toast, toast->property("title").toString());
  CHECK(toast->width() <= 342.0);
  CHECK_FALSE(title->property("truncated").toBool());
}

// Beside a tall Details card in the least window a toast has 342 px, less
// than two actions, Details, Close and a title take on one line.
TEST_CASE("A Toast with actions too narrow for one line is stacked",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Toast {
    objectName: "toast"
    title: "The station list is not new"
    body: "The server answered with a page that is not a station list at all."
    details: "HTTP 502"
    actions: ["Try again", "Open settings"]
    maximumWidth: 342
  }
)",
                                  {.width = 900}));
  const QQuickItem* const toast = toast_named(harness);
  const QQuickItem* const title =
      text_item(*toast, toast->property("title").toString());
  const QQuickItem* const body =
      text_item(*toast, toast->property("body").toString());
  const auto in_toast = [toast](const QQuickItem& item) {
    return item.mapRectToItem(toast, QRectF{0, 0, item.width(), item.height()});
  };
  REQUIRE(drive_until(
      [&] {
        return in_toast(*body).top() >= in_toast(*title).bottom() and
               toast->width() <= 342;
      },
      std::chrono::seconds{5}));
  CHECK_FALSE(title->property("truncated").toBool());
  CHECK(in_toast(*body).width() > 200);
  const QRectF whole{0, 0, toast->width(), toast->height()};
  for (const char* const name :
       {"kindIcon", "action0", "action1", "detailsButton", "closeButton"}) {
    INFO(name);
    CHECK(whole.contains(in_toast(*item_in(*toast, name))));
  }
  CHECK(in_toast(*item_in(*toast, "action0")).top() >=
        in_toast(*body).bottom());
  // The buttons keep their order.
  check_tab_order_and_ring(harness, *item_named(harness, "action0"),
                           *item_named(harness, "action1"));
}

TEST_CASE("Toast's kinds are mov::app::Toast::Kind's, in order",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const probe = &require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design
Item {
    readonly property list<int> kinds: [Toast.Info, Toast.Success, Toast.Warning, Toast.Error]
}
)"));
  const QVariantList kinds = probe->property("kinds").toList();
  REQUIRE(kinds.size() == 4);
  CHECK(kinds[0].toInt() == static_cast<int>(Kind::info));
  CHECK(kinds[1].toInt() == static_cast<int>(Kind::success));
  CHECK(kinds[2].toInt() == static_cast<int>(Kind::warning));
  CHECK(kinds[3].toInt() == static_cast<int>(Kind::error));
}
