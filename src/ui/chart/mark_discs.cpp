// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/mark_discs.hpp"

#include <QColor>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

#include "mov/app/hwm_plot_types.hpp"

namespace mov::ui {

namespace {

/// Of a disc's outline. At 6 px its sides stand off the circle by less than a
/// tenth of a pixel.
constexpr std::size_t outline_corners = 16;

[[nodiscard]] std::array<QPointF, outline_corners> unit_circle() {
  std::array<QPointF, outline_corners> out;
  std::ranges::generate(out, [i = 0]() mutable {
    const double angle = 2.0 * std::numbers::pi * i++ / outline_corners;
    return QPointF{std::cos(angle), std::sin(angle)};
  });
  return out;
}

/// Of one color, as a fan of triangles from the first corner of the outline.
void add_disc(DiscMesh& mesh, const QPointF& center, double radius,
              const QColor& color) {
  static const std::array circle = unit_circle();
  const auto first = static_cast<std::uint32_t>(mesh.corners.size());
  // Opaque, so that no alpha needs multiplying in.
  const auto red = static_cast<uchar>(color.red());
  const auto green = static_cast<uchar>(color.green());
  const auto blue = static_cast<uchar>(color.blue());
  for (const QPointF& corner : circle) {
    QSGGeometry::ColoredPoint2D at{};
    at.set(static_cast<float>(center.x() + (radius * corner.x())),
           static_cast<float>(center.y() + (radius * corner.y())), red, green,
           blue, 255);
    mesh.corners.push_back(at);
  }
  for (std::uint32_t i = 1; i + 1 < outline_corners; ++i) {
    mesh.triangles.insert(mesh.triangles.end(),
                          {first, first + i, first + i + 1});
  }
}

}  // namespace

void add_discs(DiscMesh& mesh, std::span<const QPointF> centers,
               const DiscLook& look) {
  std::ranges::for_each(centers, [&](const QPointF& center) {
    add_disc(mesh, center, look.radius, look.edge);
  });
  std::ranges::for_each(centers, [&](const QPointF& center) {
    add_disc(mesh, center, look.radius - look.edge_width, look.fill);
  });
}

MarkDiscs::MarkDiscs(QQuickItem* parent) : QQuickItem{parent} {
  setFlag(ItemHasContents);
}

MarkDiscs::~MarkDiscs() = default;

void MarkDiscs::setDiscs(const QList<app::HwmPlotDiscs>& discs) {
  if (discs_ != discs) {
    discs_ = discs;
    update();
    Q_EMIT discsChanged();
  }
}

template <class T>
void MarkDiscs::set_look(T& look, const T& value) {
  if (look != value) {
    look = value;
    update();
    Q_EMIT looksChanged();
  }
}

void MarkDiscs::setClassColors(const QList<QColor>& colors) {
  set_look(class_colors_, colors);
}
void MarkDiscs::setEdgeColor(const QColor& color) {
  set_look(edge_color_, color);
}
void MarkDiscs::setEdgeWidth(double width) { set_look(edge_width_, width); }
void MarkDiscs::setRadius(double radius) { set_look(radius_, radius); }

DiscMesh MarkDiscs::mesh() const {
  DiscMesh mesh;
  std::ranges::for_each(discs_, [&](const app::HwmPlotDiscs& discs) {
    // No color is given for the class, before the tokens are bound.
    const qsizetype ramp = discs.hwm_class.ramp();
    if (ramp >= 0 and ramp < class_colors_.size()) {
      add_discs(mesh, discs.centers,
                {.radius = radius_ * discs.hwm_class.share(),
                 .edge_width = edge_width_,
                 .fill = class_colors_[ramp],
                 .edge = edge_color_});
    }
  });
  return mesh;
}

QSGNode* MarkDiscs::updatePaintNode(QSGNode* old,
                                    UpdatePaintNodeData* /*data*/) {
  // The scene graph owns what this returns, and gives it back as `old`.
  std::unique_ptr<QSGGeometryNode> node{dynamic_cast<QSGGeometryNode*>(old)};
  const DiscMesh drawn = mesh();
  if (drawn.corners.empty()) {
    return nullptr;
  }
  if (not node) {
    node = std::make_unique<QSGGeometryNode>();
    node->setMaterial(std::make_unique<QSGVertexColorMaterial>().release());
    node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
  }
  auto geometry = std::make_unique<QSGGeometry>(
      QSGGeometry::defaultAttributes_ColoredPoint2D(),
      static_cast<int>(drawn.corners.size()),
      static_cast<int>(drawn.triangles.size()), QSGGeometry::UnsignedIntType);
  geometry->setDrawingMode(QSGGeometry::DrawTriangles);
  std::ranges::copy(drawn.corners, geometry->vertexDataAsColoredPoint2D());
  std::ranges::copy(drawn.triangles, geometry->indexDataAsUInt());
  node->setGeometry(geometry.release());
  node->markDirty(QSGNode::DirtyGeometry);
  return node.release();
}

}  // namespace mov::ui
