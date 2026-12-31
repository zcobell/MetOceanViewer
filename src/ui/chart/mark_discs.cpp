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
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <ranges>
#include <span>

#include "mov/app/hwm_plot_types.hpp"
#include "mov/core/total_size.hpp"

namespace mov::ui {

namespace {

/// Of a disc's outline. Its sides stand off the circle by less than an eighth
/// of a pixel where the radius is 6.5.
constexpr std::uint32_t outline_corners = 16;

/// Its triangles, three corners each: a fan from the first corner, so {0, 1,
/// 2}, {0, 2, 3} and so on.
constexpr std::array fan = [] {
  std::array<std::uint32_t, std::size_t{3} * (outline_corners - 2)> corners{};
  std::ranges::transform(
      std::views::iota(std::uint32_t{0},
                       static_cast<std::uint32_t>(corners.size())),
      corners.begin(),
      [](std::uint32_t i) { return i % 3 == 0 ? 0 : (i / 3) + (i % 3); });
  return corners;
}();

/// Every disc is two outlines, its edge's and its fill's.
constexpr std::size_t outlines = 2;
constexpr std::size_t bytes_of_a_disc =
    outlines *
    ((outline_corners * sizeof(QSGGeometry::ColoredPoint2D)) + sizeof(fan));

/// `radius` round (0, 0).
[[nodiscard]] std::array<QPointF, outline_corners> circle(double radius) {
  std::array<QPointF, outline_corners> out;
  std::ranges::transform(
      std::views::iota(std::uint32_t{0}, outline_corners), out.begin(),
      [radius](std::uint32_t i) {
        const double angle = 2.0 * std::numbers::pi * i / outline_corners;
        return QPointF{radius * std::cos(angle), radius * std::sin(angle)};
      });
  return out;
}

/// Adds a disc of one color at each of `centers`.
void add_filled(DiscMesh& mesh, std::span<const QPointF> centers, double radius,
                const QColor& color) {
  // Opaque, so that no alpha needs multiplying in.
  const auto corner_at =
      [red = static_cast<uchar>(color.red()),
       green = static_cast<uchar>(color.green()),
       blue = static_cast<uchar>(color.blue())](const QPointF& place) {
        QSGGeometry::ColoredPoint2D corner{};
        corner.set(static_cast<float>(place.x()), static_cast<float>(place.y()),
                   red, green, blue, 255);
        return corner;
      };
  const std::array outline = circle(radius);
  std::ranges::for_each(centers, [&](const QPointF& center) {
    const auto first = static_cast<std::uint32_t>(mesh.corners.size());
    std::ranges::transform(
        outline, std::back_inserter(mesh.corners),
        [&](const QPointF& corner) { return corner_at(center + corner); });
    std::ranges::transform(fan, std::back_inserter(mesh.triangles),
                           [first](std::uint32_t i) { return first + i; });
  });
}

}  // namespace

constinit const std::size_t MarkDiscs::max_discs =
    std::numeric_limits<int>::max() / bytes_of_a_disc;

void add_discs(DiscMesh& mesh, std::span<const QPointF> centers,
               const DiscLook& look) {
  add_filled(mesh, centers, look.radius, look.edge);
  add_filled(mesh, centers, look.radius - look.edge_width, look.fill);
}

MarkDiscs::MarkDiscs(QQuickItem* parent) : QQuickItem{parent} {
  setFlag(ItemHasContents);
}

MarkDiscs::~MarkDiscs() = default;

void MarkDiscs::setDiscs(const QList<app::HwmPlotDiscs>& discs) {
  if (discs_ != discs) {
    discs_ = discs;
    count_ = core::total_size(
        discs_ | std::views::transform(&app::HwmPlotDiscs::centers));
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
  if (tooMany()) {
    return mesh;
  }
  mesh.corners.reserve(count_ * outlines * outline_corners);
  mesh.triangles.reserve(count_ * outlines * fan.size());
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
