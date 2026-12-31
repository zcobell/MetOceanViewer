// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/shared.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app {

/// What a surface draws: a layer's marks in their classes, and where they lie.
/// All shared, so a copy costs nothing.
struct HwmPlotContent {
  core::Shared<HwmData> data;
  core::Shared<view::HwmPayload> payload;
  view::HwmAxes axes;

  friend bool operator==(const HwmPlotContent&,
                         const HwmPlotContent&) = default;
};

/// The discs of `content` on a plot of `side` pixels, in the order to draw them
/// in (view::hwm_drawing_order). n log n in the marks.
[[nodiscard]] QList<HwmPlotDiscs> discs_of(const HwmPlotContent& content,
                                           double side);

/// One drawing of the scatter plot, the Details card's or the expanded one: its
/// size in, its discs out, and what is under the pointer. All that is the same
/// at every size is HwmPlotPanel's, which owns both surfaces and gives them
/// their content.
///
/// Registered for QML by ui as the uncreatable type `HwmPlotSurface`. GUI
/// thread. Not final: QML's registration derives from it.
class HwmPlotSurface : public QObject {
  Q_OBJECT
  /// Whether anyone looks at it. Without that it places no discs, and keeps
  /// none.
  Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged FINAL)
  /// The side of the plot, which is square, in pixels.
  Q_PROPERTY(double side READ side WRITE setSide NOTIFY sideChanged FINAL)
  /// In the order to draw them in (view::hwm_drawing_order).
  Q_PROPERTY(
      QList<mov::app::HwmPlotDiscs> discs READ discs NOTIFY discsChanged FINAL)

 public:
  using QObject::QObject;
  HwmPlotSurface(const HwmPlotSurface&) = delete;
  HwmPlotSurface& operator=(const HwmPlotSurface&) = delete;
  HwmPlotSurface(HwmPlotSurface&&) = delete;
  HwmPlotSurface& operator=(HwmPlotSurface&&) = delete;
  ~HwmPlotSurface() override;

  /// Draws `content`; nullopt is a plot without a mark in it.
  void show(std::optional<HwmPlotContent> content);
  /// The mark to point at from (`x`, `y`) in pixels, the plot's upper left
  /// corner being (0, 0): the nearest one that is near enough.
  [[nodiscard]] std::optional<std::uint32_t> mark_at(double x, double y) const;

  [[nodiscard]] bool active() const noexcept { return active_; }
  void setActive(bool active);
  [[nodiscard]] double side() const noexcept { return side_; }
  void setSide(double side);
  [[nodiscard]] QList<HwmPlotDiscs> discs() const { return discs_; }

 Q_SIGNALS:
  void activeChanged();
  void sideChanged();
  void discsChanged();

 private:
  void place_discs();

  std::optional<HwmPlotContent> content_;
  bool active_ = false;
  double side_ = 0.0;
  QList<HwmPlotDiscs> discs_;
};

}  // namespace mov::app
