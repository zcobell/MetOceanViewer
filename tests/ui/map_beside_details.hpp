// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the tests of the map beside the Details card share
// (docs/chart-design.md §7.1; MapLayout.qml).

#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QtGlobal>

#include "mov/app/toast.hpp"

namespace mov::test {

/// The Details card's heights with one pane and with two (§7.1: with its top
/// at 74 it ends at y 607 and 737), and a short one, as while it loads.
inline constexpr double one_pane_card = 533;
inline constexpr double two_pane_card = 663;
inline constexpr double short_card = 320;

/// `item`'s rectangle in the window.
[[nodiscard]] inline QRectF scene_rect(const QQuickItem& item) {
  return item.mapRectToScene(QRectF{0, 0, item.width(), item.height()});
}

/// Gives `card` a height in place of what its content asks for, and keeps it:
/// a card that lays its content out late, as on a slow machine, asks again.
class HeldHeight {
 public:
  HeldHeight(QQuickItem& card, double height) : card_{&card}, height_{height} {
    held_ = QObject::connect(card_, &QQuickItem::implicitHeightChanged, card_,
                             [this] { apply(); });
    apply();
  }
  ~HeldHeight() { QObject::disconnect(held_); }
  Q_DISABLE_COPY_MOVE(HeldHeight)

  void set(double height) {
    height_ = height;
    apply();
  }

 private:
  void apply() {
    if (card_->implicitHeight() != height_) {
      card_->setImplicitHeight(height_);
    }
  }

  QQuickItem* card_;
  double height_;
  QMetaObject::Connection held_;
};

/// A source of toasts with actions, which acts on none.
class IdleToasts final : public mov::app::ToastSource {
 public:
  void act(mov::app::ActionId /*id*/,
           mov::app::RequestGeneration /*generation*/) override {}
};

/// A toast with all four buttons: two actions, Details and Close.
[[nodiscard]] inline mov::app::Toast toast_with_two_actions(
    IdleToasts& source) {
  return mov::app::Toast{
      .kind = mov::app::Toast::Kind::error,
      .message = {.title = QStringLiteral("The station list is not new"),
                  .body = QStringLiteral(
                      "The server answered with a page that is not a station "
                      "list. The list you have is kept."),
                  .details = QStringLiteral("HTTP 502 Bad Gateway")},
      .origin = mov::app::ToastOrigin{
          .source = &source,
          .generation = mov::app::RequestGeneration{1},
          .actions = {{.label = QStringLiteral("Try again"),
                       .id = mov::app::ActionId{1}},
                      {.label = QStringLiteral("Open settings"),
                       .id = mov::app::ActionId{2}}}}};
}

}  // namespace mov::test
