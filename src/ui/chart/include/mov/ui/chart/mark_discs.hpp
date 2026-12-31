// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QSGGeometry>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "mov/app/hwm_plot_types.hpp"

namespace mov::ui {

/// Triangles of one color each, for the scene graph: corners, and which three
/// of them make each triangle.
struct DiscMesh {
  std::vector<QSGGeometry::ColoredPoint2D> corners;
  std::vector<std::uint32_t> triangles;
};

/// How a class's discs look.
struct DiscLook {
  /// Of the whole disc, its edge included.
  double radius;
  double edge_width;
  QColor fill;
  QColor edge;
};

/// Adds to `mesh` a disc at each of `centers`, the later over the earlier. All
/// edges are under all fills: in a crowd they would cover the colors.
void add_discs(DiscMesh& mesh, std::span<const QPointF> centers,
               const DiscLook& look);

/// The discs of a scatter plot of high-water marks, one item for all of them:
/// ScatterPlot.qml's inside.
///
/// Not a Shape with a path for each class: its triangulation joins all discs of
/// a path, which took 0.8 s for 10,000 of them in a debug build with Mesa's
/// software renderer, and the discs of a class that lie on each other become
/// one spot. Here each disc is a fan of triangles with
/// an edge round it, in the order they are given.
///
/// The triangles have hard edges, so whoever uses it draws it into a layer of
/// several samples a pixel. Qt's software renderer draws nothing of it.
///
/// GUI thread, but for updatePaintNode, which the scene graph calls while that
/// waits. Registered for QML by ui as `MarkDiscs`; not final, since that
/// derives from it.
class MarkDiscs : public QQuickItem {
  Q_OBJECT
  Q_PROPERTY(QList<mov::app::HwmPlotDiscs> discs READ discs WRITE setDiscs
                 NOTIFY discsChanged FINAL)
  /// There are more than max_discs: none is drawn, and whoever uses it says so.
  Q_PROPERTY(bool tooMany READ tooMany NOTIFY discsChanged FINAL)
  /// The color of each class, the lowest first (Tokens.hwmClasses).
  Q_PROPERTY(QList<QColor> classColors READ classColors WRITE setClassColors
                 NOTIFY looksChanged FINAL)
  Q_PROPERTY(QColor edgeColor READ edgeColor WRITE setEdgeColor NOTIFY
                 looksChanged FINAL)
  Q_PROPERTY(double edgeWidth READ edgeWidth WRITE setEdgeWidth NOTIFY
                 looksChanged FINAL)
  /// Of the largest discs; a class's is a share of it (HwmClass::share).
  Q_PROPERTY(
      double radius READ radius WRITE setRadius NOTIFY looksChanged FINAL)

 public:
  /// The most discs that one mesh can have: Qt counts its bytes in an int.
  static const std::size_t max_discs;

  explicit MarkDiscs(QQuickItem* parent = nullptr);
  MarkDiscs(const MarkDiscs&) = delete;
  MarkDiscs& operator=(const MarkDiscs&) = delete;
  MarkDiscs(MarkDiscs&&) = delete;
  MarkDiscs& operator=(MarkDiscs&&) = delete;
  ~MarkDiscs() override;

  [[nodiscard]] QList<app::HwmPlotDiscs> discs() const { return discs_; }
  void setDiscs(const QList<app::HwmPlotDiscs>& discs);
  [[nodiscard]] bool tooMany() const noexcept { return count_ > max_discs; }
  [[nodiscard]] QList<QColor> classColors() const { return class_colors_; }
  void setClassColors(const QList<QColor>& colors);
  [[nodiscard]] QColor edgeColor() const { return edge_color_; }
  void setEdgeColor(const QColor& color);
  [[nodiscard]] double edgeWidth() const noexcept { return edge_width_; }
  void setEdgeWidth(double width);
  [[nodiscard]] double radius() const noexcept { return radius_; }
  void setRadius(double radius);

  /// All discs, as they are drawn; none where there are too many.
  [[nodiscard]] DiscMesh mesh() const;

 Q_SIGNALS:
  void discsChanged();
  void looksChanged();

 protected:
  QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

 private:
  template <class T>
  void set_look(T& look, const T& value);

  QList<app::HwmPlotDiscs> discs_;
  std::size_t count_ = 0;
  QList<QColor> class_colors_;
  QColor edge_color_;
  double edge_width_ = 1.0;
  double radius_ = 5.0;
};

}  // namespace mov::ui
