// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_pointer.hpp"

#include <QPointF>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/map_camera.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

template <io::CatalogProvider P>
[[nodiscard]] const view::StationPayload* payload_of(
    const StationLayers& layers) {
  const SharedLayer<P>& layer = layers.layer<P>();
  return layer ? &layer->payload : nullptr;
}

/// The payload whose source `layer` draws, or nullptr before its
/// provider's layer is installed.
[[nodiscard]] const view::StationPayload* payload_of(
    const StationLayers& layers, view::CatalogLayer layer) {
  switch (layer) {
    case view::CatalogLayer::coops_gauges:
    case view::CatalogLayer::coops_predictions:
      return payload_of<core::provider::Coops>(layers);
    case view::CatalogLayer::ndbc:
      return payload_of<core::provider::Ndbc>(layers);
    case view::CatalogLayer::usgs:
      break;
  }
  return payload_of<core::provider::Usgs>(layers);
}

}  // namespace

MapPointer::MapPointer(const MapCamera& camera, const StationLayers& layers,
                       Selection& selection, QObject* parent)
    : QObject{parent}, camera_{camera}, layers_{layers}, selection_{selection} {
  QObject::connect(&camera_, &MapCamera::settled, this,
                   &MapPointer::repick_hover);
  QObject::connect(&layers_, &StationLayers::shownChanged, this,
                   &MapPointer::repick_hover);
  QObject::connect(&layers_, &StationLayers::installed, this,
                   &MapPointer::repick_hover);
}

MapPointer::~MapPointer() = default;

void MapPointer::tapAt(QPointF point) {
  if (auto picked = pick_at(point)) {
    selection_.select(*picked);
  }
}

void MapPointer::hoverAt(QPointF point) {
  hover_point_ = point;
  set_hovered(pick_at(point));
}

void MapPointer::hoverExited() {
  hover_point_.reset();
  set_hovered(std::nullopt);
}

void MapPointer::repick_hover() {
  if (hover_point_) {
    set_hovered(pick_at(*hover_point_));
  }
}

std::optional<view::StationRef> MapPointer::pick_at(QPointF point) const {
  const std::optional<view::CameraView>& view = camera_.current();
  if (not view) {
    return std::nullopt;
  }
  const auto pointer =
      view::mercator_at(*view, {.x = point.x(), .y = point.y()});
  if (not pointer) {
    return std::nullopt;
  }
  std::vector<view::PickLayer> layers;
  layers.reserve(view::every_catalog_layer.size());
  for (const view::CatalogLayer layer : view::every_catalog_layer) {
    if (const view::StationPayload* payload = payload_of(layers_, layer)) {
      layers.emplace_back(view::CatalogPickLayer{
          .payload = *payload, .shown = layers_.shown(), .layer = layer});
    }
  }
  return view::pick(layers, *pointer, view->scale, view::pick_tolerance);
}

void MapPointer::set_hovered(std::optional<view::StationRef> hovered) {
  if (hovered == hovered_) {
    return;
  }
  hovered_ = std::move(hovered);
  Q_EMIT hoveredChanged();
}

}  // namespace mov::app
