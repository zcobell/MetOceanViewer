// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Toast (src/ui/qml/design/Toast.qml; docs/gui-design.md §4.6,
// §6.4): the checklist, its announcement, its kinds in both themes, its
// details, and the toasts of a NotificationListModel shown as Toasts, as
// the toast area binds them.

#include <QAccessible>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QVariant>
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

/// The Toast's child named `name`.
QQuickItem* in_toast(const QQuickItem& toast, const char* name) {
  auto* const item = toast.findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("item " << name);
  REQUIRE(item != nullptr);
  return item;
}

/// The Toasts ToastListProbe shows, top to bottom: the delegates its
/// Repeater made, which are the probe's child items but not its QObject
/// children.
std::vector<QQuickItem*> toasts_in(const QuickHarness& harness) {
  const auto* const probe = qobject_cast<const QQuickItem*>(&harness.root());
  REQUIRE(probe != nullptr);
  std::vector<QQuickItem*> toasts;
  for (QQuickItem* const child : probe->childItems()) {
    if (child->property("title").isValid()) {
      toasts.push_back(child);
    }
  }
  return toasts;
}

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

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
  QQuickItem* const toast = toast_named(harness);
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(toast);
  REQUIRE(node != nullptr);
  CHECK(node->text(QAccessible::Description) ==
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
    const QQuickItem* const icon = in_toast(*toast_named(harness), "kindIcon");
    CHECK(icon->property("text").toString() == icon_glyph(harness, c.icon));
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
  const QQuickItem* const icon = in_toast(*toast_named(harness), "kindIcon");
  CHECK(icon->property("text").toString() == icon_glyph(harness, "info"));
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
  harness.click(*in_toast(*toast, "closeButton"));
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
  QQuickItem* const button = in_toast(*toast, "detailsButton");
  const QQuickItem* const details = in_toast(*toast, "detailsText");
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
  CHECK_FALSE(in_toast(*toast, "detailsButton")->isVisible());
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

TEST_CASE(
    "A NotificationListModel's toasts show as Toasts that act and dismiss",
    "[ui][controls]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  RecordingSource source;
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load(
      QStringLiteral("MetOceanViewerTests"), QStringLiteral("ToastListProbe"),
      {{QStringLiteral("notifications"),
        QVariant::fromValue(static_cast<QObject*>(&model))}})));
  REQUIRE(harness.show());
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
  harness.click(*item_named(harness, "action0"));
  REQUIRE(source.acted.size() == 1);
  CHECK(source.acted[0].id.value == 3);
  CHECK(source.acted[0].generation.value == 7);
  CHECK(model.rowCount({}) == 1);

  // Close dismisses the other.
  harness.click(*harness.find(QStringLiteral("closeButton")));
  CHECK(model.rowCount({}) == 0);
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");
}

// What G6's catalog refresh posts (mov/app/refresh_toasts.hpp): a success
// and a stalled refresh, a long title and a body of two sentences. Fit:
// each title shows whole, and each toast fits the probe's 800 px.
TEST_CASE("The catalog refresh's toasts show whole titles in 800 px",
          "[ui][controls]") {
  ManualTime time{start};
  mov::app::NotificationListModel model{time};
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load(
      QStringLiteral("MetOceanViewerTests"), QStringLiteral("ToastListProbe"),
      {{QStringLiteral("notifications"),
        QVariant::fromValue(static_cast<QObject*>(&model))}})));
  REQUIRE(harness.show());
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
        "  AlertMessage \"The USGS station list was updated\"\n"
        "    Button \"Close\"\n"
        "  AlertMessage \"The USGS station list was not updated\"\n"
        "    Button \"Close\"\n");
  const std::vector<QQuickItem*> toasts = toasts_in(harness);
  REQUIRE(toasts.size() == 2);
  const double window_width = harness.root().property("width").toDouble();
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
