// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house DialogFrame (src/ui/qml/design/DialogFrame.qml;
// docs/gui-design.md §6.4): a ModalHost with a header, a body and a
// footer. ModalHost's test covers the scrim, the focus trap, Escape and
// the focus going back.

#include <QFont>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// The window the dialogs open in: room for a dialog with a footer.
constexpr RootSize window_size{.width = 640, .height = 400};

const QByteArray full_dialog = R"(
  DialogFrame {
    id: dialog
    objectName: "dialog"
    title: "<b>Settings</b>"
    subtitle: "Changes apply immediately"
    glyph: Icons.settings
    TextLabel { objectName: "content"; text: "Body" }
    buttons: [
      Button { objectName: "cancel"; text: "Cancel"; onClicked: dialog.close() },
      Button { objectName: "save"; variant: Button.Primary; text: "Save" }
    ]
  }
)";

const QByteArray bare_dialog = R"(
  DialogFrame {
    objectName: "dialog"
    title: "About"
    bodyPadding: 0
    TextLabel { objectName: "content"; text: "Version 5" }
  }
)";

/// Loads `body`, opens its dialog and returns it.
QObject* open_dialog(QuickHarness& harness, const QByteArray& body) {
  static_cast<void>(load_controls(harness, body, window_size));
  QObject* const dialog = popup_named(harness, "dialog");
  open_popup(*dialog);
  return dialog;
}

}  // namespace

TEST_CASE("DialogFrame is a Dialog named by its title, its parts in order",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  static_cast<void>(open_dialog(harness, full_dialog));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Dialog \"<b>Settings</b>\" focused\n"
        "    StaticText \"Changes apply immediately\"\n"
        "    Button \"Close\"\n"
        "    StaticText \"Body\"\n"
        "    Button \"Cancel\"\n"
        "    Button \"Save\"\n");
}

TEST_CASE("DialogFrame needs a title", "[ui][controls][dialog]") {
  QuickHarness harness;
  const auto loaded = harness.load_source(
      "import QtQuick\nimport MetOceanViewer.Design\n"
      "Item { DialogFrame {} }\n");
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error().contains(QStringLiteral("title")));
}

TEST_CASE("Tab goes through the header, the body and the footer, and wraps",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  CHECK(dialog->property("activeFocus").toBool());
  const QQuickItem* const close = item_named(harness, "closeButton");
  const QQuickItem* const cancel = item_named(harness, "cancel");
  const QQuickItem* const save = item_named(harness, "save");
  tab(harness);
  CHECK(close->hasActiveFocus());
  tab(harness);
  CHECK(cancel->hasActiveFocus());
  tab(harness);
  CHECK(save->hasActiveFocus());
  tab(harness);
  CHECK(close->hasActiveFocus());
}

TEST_CASE("DialogFrame's Close button and Escape close it",
          "[ui][controls][dialog]") {
  SECTION("Close") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.click(*item_named(harness, "closeButton"));
    CHECK(wait_until_open(*dialog, false));
  }
  SECTION("Escape") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.press_key(Qt::Key_Escape);
    CHECK(wait_until_open(*dialog, false));
  }
  SECTION("a footer button") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.click(*item_named(harness, "cancel"));
    CHECK(wait_until_open(*dialog, false));
  }
}

TEST_CASE("DialogFrame's header shows its title, subtitle and icon as plain text",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  // Markup in a title is shown as typed (decision S10; the harness checks
  // every text item when it is destroyed).
  const QQuickItem* const title =
      text_item(*dialog, QStringLiteral("<b>Settings</b>"));
  CHECK(title->property("font").value<QFont>().pixelSize() ==
        token(harness, "titleSize").toInt());
  const QQuickItem* const subtitle =
      text_item(*dialog, QStringLiteral("Changes apply immediately"));
  const QQuickItem* const tile = item_named(harness, "glyphTile");
  CHECK(tile->isVisible());
  const QQuickItem* const icon = icon_of(harness, *tile, "settings");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*title) == token_color(harness, "textPrimary"));
    CHECK(color_of(*subtitle) == token_color(harness, "textSecondary"));
    CHECK(color_of(*tile) == token_color(harness, "accentSoft"));
    CHECK(color_of(*icon) == token_color(harness, "textAccent"));
  }
}

TEST_CASE("DialogFrame draws no subtitle, icon or footer it was not given",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, bare_dialog);
  CHECK_FALSE(item_named(harness, "glyphTile")->isVisible());
  CHECK_FALSE(item_named(harness, "footer")->isVisible());
  // The body reaches the bottom of the dialog.
  const QQuickItem* const body = item_named(harness, "body");
  const QQuickItem* const face = part(*dialog, "background");
  CHECK(body->mapToItem(face, QPointF{0.0, body->height()}).y() ==
        face->height());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Dialog \"About\" focused\n"
        "    Button \"Close\"\n"
        "    StaticText \"Version 5\"\n");
}

TEST_CASE("DialogFrame sizes itself from its body, inside bodyPadding",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  const QQuickItem* const face = part(*dialog, "background");
  const QQuickItem* const header = item_named(harness, "header");
  const QQuickItem* const footer = item_named(harness, "footer");
  const QQuickItem* const content = item_named(harness, "content");
  const double padding = token(harness, "space6").toDouble();
  CHECK(content->mapToItem(face, QPointF{}) ==
        QPointF{padding, header->height() + padding});
  CHECK(face->height() ==
        header->height() + content->height() + 2 * padding + footer->height());
}

TEST_CASE("DialogFrame with no bodyPadding lays its body edge to edge",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, bare_dialog);
  const QQuickItem* const header = item_named(harness, "header");
  CHECK(item_named(harness, "content")
            ->mapToItem(part(*dialog, "background"), QPointF{}) ==
        QPointF{0.0, header->height()});
}

TEST_CASE("DialogFrame's surface is solid and its lines thicken in high contrast",
          "[ui][controls][dialog]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  auto* const face = part(*dialog, "background")
                         ->findChild<QQuickItem*>(QStringLiteral("face"));
  REQUIRE(face != nullptr);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
  }
  const QQuickItem* const divider = item_named(harness, "headerDivider");
  CHECK(color_of(*divider) == token_color(harness, "divider"));
  const double thin = divider->height();
  check_outline_thickens(harness, *face);
  CHECK(divider->height() > thin);
}
