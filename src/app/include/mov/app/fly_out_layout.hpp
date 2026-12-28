// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <optional>

#include "mov/view/fly_out.hpp"

namespace mov::app {

/// view::FlyOut as QML reads it: where the fly-out's discs stand on the map, in
/// its logical pixels (decision 154). Registered for QML by ui as the value
/// type `flyOutLayout`.
class FlyOutLayout {
  Q_GADGET
  /// There is one: the stations fit. If not, nothing else means anything.
  Q_PROPERTY(bool fits READ fits FINAL)
  Q_PROPERTY(QPointF middle READ middle FINAL)
  Q_PROPERTY(double reach READ reach FINAL)
  Q_PROPERTY(double discRadius READ discRadius FINAL)
  Q_PROPERTY(bool labelled READ labelled FINAL)
  Q_PROPERTY(double captionTop READ captionTop FINAL)

 public:
  FlyOutLayout() = default;
  /// Of `count` stations about `at`, in `room`.
  FlyOutLayout(int count, QPointF at, const QRectF& room);

  /// The disc of station `index`; the middle for an index without one.
  Q_INVOKABLE [[nodiscard]] QPointF centerOf(int index) const;
  /// Its label stands left of it.
  Q_INVOKABLE [[nodiscard]] bool isLeft(int index) const;
  /// The widest its label may be.
  Q_INVOKABLE [[nodiscard]] double labelRoom(int index) const;

  [[nodiscard]] bool fits() const noexcept { return layout_.has_value(); }
  [[nodiscard]] QPointF middle() const;
  [[nodiscard]] double reach() const;
  [[nodiscard]] double discRadius() const;
  [[nodiscard]] bool labelled() const;
  [[nodiscard]] double captionTop() const;

  friend bool operator==(const FlyOutLayout&, const FlyOutLayout&) = default;

 private:
  /// nullptr for an index without a disc.
  [[nodiscard]] const view::FlyOutSpot* spot(int index) const;

  std::optional<view::FlyOut> layout_;
};

}  // namespace mov::app
