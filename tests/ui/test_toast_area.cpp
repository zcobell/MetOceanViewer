// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The toast area (src/ui/qml/ToastArea.qml; docs/gui-design.md §4.6,
// §6.6): a NotificationListModel's rows as house Toasts that act and
// dismiss through the model, each announced once, the focus given back
// when a toast that holds it leaves, and the widest toast inside the
// narrowest window. The window is always the narrowest the app allows
// (Tokens.windowMinimumWidth).

#include <QAccessible>
#include <QByteArray>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <iterator>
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

/// The area at the bottom center of the narrowest window the app allows,
/// its toasts capped at the window's width less the margins (the Shell
/// caps them tighter, clear of the map's corner), with a button before it (the
/// focus's owner before a toast takes it; in a Loader, so a test can destroy
/// it) and `fallback`, the map's stand-in.
const QByteArray area_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    required property NotificationListModel notifications
    width: Tokens.windowMinimumWidth
    height: 400
    Item {
        id: fallback
        objectName: "fallback"
    }
    Loader {
        objectName: "beforeLoader"
        sourceComponent: Button {
            objectName: "before"
            text: "Before"
        }
    }
    ToastArea {
        objectName: "toastArea"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Tokens.space4
        notifications: root.notifications
        focusFallback: fallback
        maximumToastWidth: root.width - 2 * Tokens.space4
    }
}
)";

/// Loads area_in_window over `model`, shows it and returns the root.
QObject& load_area(QuickHarness& harness,
                   mov::app::NotificationListModel& model) {
  QObject& root = require_loaded(harness.load_source(
      area_in_window, {{QStringLiteral("notifications"),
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

/// The one Toast the area shows.
QQuickItem* only_toast(const QuickHarness& harness) {
  const std::vector<QQuickItem*> toasts = toasts_in(harness);
  REQUIRE(toasts.size() == 1);
  return toasts.front();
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

/// An error from `source` about request 7, with one action, Retry (3).
mov::app::Toast retry_toast(RecordingSource& source) {
  return mov::app::Toast{
      .kind = Kind::error,
      .message = {.title = QStringLiteral("Refresh failed"),
                  .body = QStringLiteral("NOAA did not answer."),
                  .details = {}},
      .origin =
          mov::app::ToastOrigin{.source = &source,
                                .generation = mov::app::RequestGeneration{7},
                                .actions = {{.label = QStringLiteral("Retry"),
                                             .id = mov::app::ActionId{3}}}}};
}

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
  model.post(retry_toast(source));
  const std::vector<QQuickItem*> toasts = toasts_in(harness);
  REQUIRE(toasts.size() == 2);
  // The column stacks them at the next polish; until then they overlap.
  REQUIRE(drive_until(
      [&toasts] {
        return toasts[1]->y() >= toasts[0]->y() + toasts[0]->height();
      },
      std::chrono::seconds{5}));

  SECTION("as AlertMessages with their buttons and kind icons") {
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
    CHECK(item_in(*toasts[0], "kindIcon")->property("glyph").toString() ==
          icon_glyph(harness, "warning"));
    CHECK(item_in(*toasts[1], "kindIcon")->property("glyph").toString() ==
          icon_glyph(harness, "error"));
  }

  SECTION("an action acts through the model and removes the toast") {
    harness.click(*item_in(*toasts[1], "action0"));
    REQUIRE(source.acted.size() == 1);
    CHECK(source.acted[0].id.value == 3);
    CHECK(source.acted[0].generation.value == 7);
    CHECK(model.rowCount({}) == 1);
    CHECK(toasts_in(harness) == std::vector{toasts[0]});
  }

  SECTION("Close dismisses the row") {
    harness.click(*item_in(*toasts[0], "closeButton"));
    CHECK(model.rowCount({}) == 1);
    CHECK(source.acted.empty());
    REQUIRE(toasts_in(harness).size() == 1);
    CHECK(toasts_in(harness).front()->property("title").toString() ==
          QStringLiteral("Refresh failed"));
  }
}

// What G6's catalog refresh posts (mov/app/refresh_toasts.hpp): a success
// and a stalled refresh, a long title and a body of two sentences. Each
// title shows whole.
TEST_CASE(
    "The catalog refresh's toasts show whole titles in the narrowest "
    "window",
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
  for (const QQuickItem* const toast : toasts) {
    const QString title = toast->property("title").toString();
    INFO("toast " << title.toStdString());
    CHECK_FALSE(text_item(*toast, title)->property("truncated").toBool());
    CHECK(toast->width() <= window_width);
  }
  CHECK(item_in(*toasts[0], "kindIcon")->property("glyph").toString() ==
        icon_glyph(harness, "check_circle"));
  CHECK(item_in(*toasts[1], "kindIcon")->property("glyph").toString() ==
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
  const QQuickItem* const last = toasts_in(harness).at(2);
  // A row leaving keeps the others, before and after it.
  model.dismiss(1);
  CHECK(toasts_in(harness).at(0) == first);
  model.dismiss(0);
  CHECK(toasts_in(harness).at(0) == last);

  std::vector<QString> heard;
  std::ranges::transform(announcements.heard(), std::back_inserter(heard),
                         &Announcements::Heard::message);
  CHECK(heard == std::vector<QString>{QStringLiteral("Catalog updated"),
                                      QStringLiteral("Write failed"),
                                      QStringLiteral("Added 3 files")});
}

TEST_CASE("A toast that becomes another is announced again, a step is not",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  const Announcements announcements;
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  const auto about = [&source](Kind kind, const char* title, const char* body) {
    mov::app::Toast toast = plain_toast(kind, title);
    toast.message.body = QString::fromLatin1(body);
    toast.origin = mov::app::ToastOrigin{
        .source = &source, .generation = {.value = 1}, .actions = {}};
    return toast;
  };
  model.post(about(Kind::info, "Reading 4 files", "1 of 4 done"));
  REQUIRE(model.update(about(Kind::info, "Reading 4 files", "2 of 4 done")));
  const auto some_turns = [] {
    REQUIRE(drive_until([n = 0]() mutable { return ++n > 20; },
                        std::chrono::seconds{5}));
  };
  some_turns();
  CHECK(announcements.heard().size() == 1);
  // The kind, the title and the body at once: one announcement of them all.
  REQUIRE(model.update(about(Kind::error, "Export failed", "Disk full.")));
  REQUIRE(drive_until([&] { return announcements.heard().size() > 1; },
                      std::chrono::seconds{5}));
  some_turns();
  REQUIRE(announcements.heard().size() == 2);
  CHECK(announcements.heard()[1].message ==
        QStringLiteral("Export failed. Disk full."));
  CHECK(announcements.heard()[1].politeness ==
        QAccessible::AnnouncementPoliteness::Assertive);
}

// However the toast that holds the focus leaves, the focus goes back to the
// item that had it before, with the ring when the keyboard took it there.
TEST_CASE("A toast that leaves with the focus gives it back",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  QuickHarness harness;
  static_cast<void>(load_area(harness, model));
  QQuickItem* const before = item_named(harness, "before");
  // Tab to `name` in the one toast, from the button before the area.
  const auto tab_into_toast = [&harness, before](const char* name) {
    tab(harness);
    REQUIRE(before->hasActiveFocus());
    tab(harness);
    REQUIRE(item_in(*only_toast(harness), name)->hasActiveFocus());
  };

  SECTION("dismissed from the keyboard, the ring shown") {
    model.post(plain_toast(Kind::error, "Write failed"));
    tab_into_toast("closeButton");
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
    CHECK(before->property("visualFocus").toBool());
  }

  SECTION("dismissed by a click, no ring") {
    model.post(plain_toast(Kind::error, "Write failed"));
    harness.click(*before);
    REQUIRE(before->hasActiveFocus());
    harness.click(*item_in(*only_toast(harness), "closeButton"));
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
    CHECK_FALSE(before->property("visualFocus").toBool());
  }

  SECTION("acted on") {
    model.post(retry_toast(source));
    tab_into_toast("action0");
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(source.acted.size() == 1);
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
  }

  SECTION("expired") {
    model.post(plain_toast(Kind::info, "Catalog updated"));
    tab_into_toast("closeButton");
    time.advance(mov::app::NotificationListModel::lifetime);
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
  }

  SECTION("withdrawn by its source") {
    model.post(retry_toast(source));
    tab_into_toast("action0");
    source.withdraw(mov::app::RequestGeneration{7});
    CHECK(model.rowCount({}) == 0);
    CHECK(before->hasActiveFocus());
  }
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
    harness.click(*item_in(*only_toast(harness), "closeButton"));
  }

  SECTION("the item that had it is hidden") {
    QQuickItem* const before = item_named(harness, "before");
    harness.click(*before);
    REQUIRE(before->hasActiveFocus());
    tab(harness);
    REQUIRE(item_in(*only_toast(harness), "closeButton")->hasActiveFocus());
    before->setVisible(false);
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  }

  SECTION("the item that had it is destroyed") {
    QQuickItem* const before = item_named(harness, "before");
    harness.click(*before);
    REQUIRE(before->hasActiveFocus());
    tab(harness);
    REQUIRE(item_in(*only_toast(harness), "closeButton")->hasActiveFocus());
    REQUIRE(item_named(harness, "beforeLoader")->setProperty("active", false));
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  }

  CHECK(model.rowCount({}) == 0);
  CHECK(fallback->hasActiveFocus());
}

// Decision 100: the window's width never depends on a toast's copy. A
// toast wider than the cap wraps its body; its buttons stay inside.
TEST_CASE("The area caps its toasts; a long one wraps its body",
          "[ui][shell][toasts]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  QuickHarness harness;
  const QObject& root = load_area(harness, model);
  const double window_width = root.property("width").toDouble();
  REQUIRE(window_width == token(harness, "windowMinimumWidth").toDouble());
  const double cap = window_width - 2 * token(harness, "space4").toDouble();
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
          .actions = {{.label = QStringLiteral("Try again"),
                       .id = mov::app::ActionId{1}},
                      {.label = QStringLiteral("Open settings"),
                       .id = mov::app::ActionId{2}}}}});
  QQuickItem* const toast = only_toast(harness);
  INFO("toast " << toast->width() << " px, cap " << cap << " px");
  CHECK(toast->width() <= cap);
  const QQuickItem* const body =
      text_item(*toast, toast->property("body").toString());
  CHECK(body->property("lineCount").toInt() > 1);
  const QQuickItem* const close = item_in(*toast, "closeButton");
  const QPointF close_end =
      close->mapToItem(toast, QPointF{close->width(), 0.0});
  CHECK(close_end.x() <= toast->width());
}
