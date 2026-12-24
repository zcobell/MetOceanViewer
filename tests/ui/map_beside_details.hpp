// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the tests of the map beside the Details card share
// (docs/chart-design.md §7.1; MapLayout.qml).

#include <QQuickItem>
#include <QRectF>
#include <QString>

#include "mov/app/toast.hpp"

namespace mov::test {

/// The Details card's heights with one pane and with two (§7.1: with its top
/// at 74 it ends at y 602 and 731), and a short one, as while it loads.
inline constexpr double one_pane_card = 528;
inline constexpr double two_pane_card = 657;
inline constexpr double short_card = 320;

/// `item`'s rectangle in the window.
[[nodiscard]] inline QRectF scene_rect(const QQuickItem& item) {
  return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
}

/// A source of toasts with actions, which acts on none.
class IdleToasts final : public app::ToastSource {
 public:
  void act(app::ActionId /*id*/,
           app::RequestGeneration /*generation*/) override {}
};

/// A toast with all four buttons: two actions, Details and Close.
[[nodiscard]] inline app::Toast toast_with_two_actions(IdleToasts& source) {
  return app::Toast{
      .kind = app::Toast::Kind::error,
      .message = {.title = QStringLiteral("The station list is not new"),
                  .body = QStringLiteral(
                      "The server answered with a page that is not a station "
                      "list. The list you have is kept."),
                  .details = QStringLiteral("HTTP 502 Bad Gateway")},
      .origin = app::ToastOrigin{
          .source = &source,
          .generation = app::RequestGeneration{1},
          .actions = {{.label = QStringLiteral("Try again"),
                       .id = app::ActionId{1}},
                      {.label = QStringLiteral("Open settings"),
                       .id = app::ActionId{2}}}}};
}

}  // namespace mov::test
