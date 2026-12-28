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
#include <QRectF>
#include <QString>
#include <algorithm>
#include <array>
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
    Column {
      objectName: "content"
      TextLabel { text: "Body" }
      Button { objectName: "apply"; text: "Apply" }
    }
    buttons: [
      Button { objectName: "cancel"; text: "Cancel"; onClicked: dialog.close() },
      Button { objectName: "save"; variant: Button.Primary; text: "Save" }
    ]
  }
)";

const QByteArray dialog_with_controls = R"(
  DialogFrame {
    objectName: "dialog"
    title: "Water level"
    headerControls: [
      Button { objectName: "first"; text: "Table" },
      IconButton { objectName: "second"; glyph: Icons.download; text: "Export" }
    ]
    Button { objectName: "content"; text: "Body" }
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
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(open_dialog(harness, full_dialog));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Dialog \"<b>Settings</b>\" focused\n"
        "    StaticText \"Changes apply immediately\"\n"
        "    Button \"Close\"\n"
        "    StaticText \"Body\"\n"
        "    Button \"Apply\"\n"
        "    Button \"Cancel\"\n"
        "    Button \"Save\"\n");
}

TEST_CASE("DialogFrame needs a title", "[ui][controls]") {
  check_requires("DialogFrame {}", "title");
}

TEST_CASE("Tab goes through the header, the body and the footer, and wraps",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  CHECK(dialog->property("activeFocus").toBool());
  const QQuickItem* const close = item_named(harness, "closeButton");
  const QQuickItem* const apply = item_named(harness, "apply");
  const QQuickItem* const cancel = item_named(harness, "cancel");
  const QQuickItem* const save = item_named(harness, "save");
  tab(harness);
  CHECK(close->hasActiveFocus());
  tab(harness);
  CHECK(apply->hasActiveFocus());
  tab(harness);
  CHECK(cancel->hasActiveFocus());
  tab(harness);
  CHECK(save->hasActiveFocus());
  tab(harness);
  CHECK(close->hasActiveFocus());
}

TEST_CASE("DialogFrame's Close button and Escape close it", "[ui][controls]") {
  SECTION("Close") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.click(*item_named(harness, "closeButton"));
    CHECK(wait_until_closed(*dialog));
  }
  SECTION("Escape") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.press_key(Qt::Key_Escape);
    CHECK(wait_until_closed(*dialog));
  }
  SECTION("a footer button") {
    QuickHarness harness;
    const QObject* const dialog = open_dialog(harness, full_dialog);
    harness.click(*item_named(harness, "cancel"));
    CHECK(wait_until_closed(*dialog));
  }
}

TEST_CASE(
    "DialogFrame's header shows its title, subtitle and icon as plain text",
    "[ui][controls]") {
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

TEST_CASE("DialogFrame's header controls stand between the title and Close",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, dialog_with_controls);
  const QQuickItem* const header = item_named(harness, "header");
  const auto place = [&](const QQuickItem& item) {
    return item.mapRectToItem(header,
                              QRectF{0.0, 0.0, item.width(), item.height()});
  };
  const QQuickItem* const title =
      text_item(*dialog, QStringLiteral("Water level"));
  const QRectF first = place(*item_named(harness, "first"));
  const QRectF second = place(*item_named(harness, "second"));
  const QRectF close = place(*item_named(harness, "closeButton"));
  const double gap = token(harness, "space2").toDouble();
  CHECK(second.left() == first.right() + gap);
  CHECK(close.left() == second.right() + gap);
  CHECK(place(*title).right() + token(harness, "space3").toDouble() ==
        first.left());
  CHECK(first.center().y() == close.center().y());
  // The dialog is wide enough for them all.
  CHECK_FALSE(title->property("truncated").toBool());
  // So Tab and a screen reader go, too.
  for (const char* const name : {"first", "second", "closeButton", "content"}) {
    tab(harness);
    CHECK(item_named(harness, name)->hasActiveFocus());
  }
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Dialog \"Water level\" focused\n"
        "    Button \"Table\"\n"
        "    Button \"Export\"\n"
        "    Button \"Close\"\n"
        "    Button \"Body\" focused\n");
}

TEST_CASE("DialogFrame's leading button stands at the footer's left end",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(open_dialog(harness, R"(
  DialogFrame {
    objectName: "dialog"
    title: "Shift"
    Button { objectName: "content"; text: "Body" }
    leadingButtons: Button { objectName: "remove"; text: "Remove" }
    buttons: Button { objectName: "apply"; text: "Apply" }
  }
)"));
  const QQuickItem* const footer = item_named(harness, "footer");
  const auto place = [&](const QQuickItem& item) {
    return item.mapRectToItem(footer,
                              QRectF{0.0, 0.0, item.width(), item.height()});
  };
  const QRectF remove = place(*item_named(harness, "remove"));
  const QRectF apply = place(*item_named(harness, "apply"));
  CHECK(remove.left() == footer->width() - apply.right());
  CHECK(remove.center().y() == apply.center().y());
  CHECK(remove.right() < apply.left());
  // The body before it, and it before the others.
  for (const char* const name : {"closeButton", "content", "remove", "apply"}) {
    tab(harness);
    CHECK(item_named(harness, name)->hasActiveFocus());
  }
}

TEST_CASE("DialogFrame draws no subtitle, icon or footer it was not given",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, bare_dialog);
  CHECK_FALSE(item_named(harness, "glyphTile")->isVisible());
  CHECK_FALSE(item_named(harness, "footer")->isVisible());
  // The body reaches the bottom of the dialog.
  const QQuickItem* const body = item_named(harness, "body");
  const QQuickItem* const surface = part(*dialog, "background");
  CHECK(body->mapToItem(surface, QPointF{0.0, body->height()}).y() ==
        surface->height());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Dialog \"About\" focused\n"
        "    Button \"Close\"\n"
        "    StaticText \"Version 5\"\n");
}

TEST_CASE("DialogFrame sizes itself from its body, inside bodyPadding",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  const QQuickItem* const surface = part(*dialog, "background");
  const QQuickItem* const header = item_named(harness, "header");
  const QQuickItem* const footer = item_named(harness, "footer");
  const QQuickItem* const content = item_named(harness, "content");
  const double padding = token(harness, "space6").toDouble();
  CHECK(content->mapToItem(surface, QPointF{}) ==
        QPointF{padding, header->height() + padding});
  CHECK(surface->height() ==
        header->height() + content->height() + 2 * padding + footer->height());
  // As wide as its widest part, so the header's lines show whole.
  CHECK(surface->width() ==
        std::max({header->implicitWidth(), content->width() + 2 * padding,
                  footer->implicitWidth()}));
  for (const char* const line :
       {"<b>Settings</b>", "Changes apply immediately"}) {
    INFO("header line " << line);
    CHECK_FALSE(text_item(*dialog, QString::fromLatin1(line))
                    ->property("truncated")
                    .toBool());
  }
  // The Close button keeps its margin to the right edge.
  const QQuickItem* const close = item_named(harness, "closeButton");
  CHECK(close->mapToItem(header, QPointF{close->width(), 0.0}).x() +
            token(harness, "space4").toDouble() ==
        header->width());
}

TEST_CASE("DialogFrame with no bodyPadding lays its body edge to edge",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, bare_dialog);
  const QQuickItem* const header = item_named(harness, "header");
  CHECK(item_named(harness, "content")
            ->mapToItem(part(*dialog, "background"), QPointF{}) ==
        QPointF{0.0, header->height()});
}

TEST_CASE(
    "DialogFrame's surface is solid and its lines thicken in high contrast",
    "[ui][controls]") {
  QuickHarness harness;
  const QObject* const dialog = open_dialog(harness, full_dialog);
  const QQuickItem* const face = face_of(*dialog);
  const std::array dividers{item_named(harness, "headerDivider"),
                            item_named(harness, "footerDivider")};
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
    for (const QQuickItem* const divider : dividers) {
      CHECK(color_of(*divider) == token_color(harness, "divider"));
    }
  }
  const double thin = token(harness, "outlineWidth").toDouble();
  for (const QQuickItem* const divider : dividers) {
    CHECK(divider->height() == thin);
  }
  check_outline_thickens(harness, *face);
  for (const QQuickItem* const divider : dividers) {
    CHECK(divider->height() > thin);
  }
}
