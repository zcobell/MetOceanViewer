// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_pointer.hpp"

#include <QPointF>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

MapPointer::MapPointer(const MapCamera& camera, const StationLayers& layers,
                       const ProjectLayerListModel& projects,
                       Selection& selection, QObject* parent)
    : QObject{parent},
      camera_{camera},
      projects_{projects},
      layers_{layers},
      selection_{selection} {
  QObject::connect(&camera_, &MapCamera::settled, this,
                   &MapPointer::repick_hover);
  QObject::connect(&layers_, &StationLayers::shownChanged, this,
                   &MapPointer::repick_hover);
  QObject::connect(&layers_, &StationLayers::installed, this,
                   &MapPointer::repick_hover);
  QObject::connect(&projects_, &ProjectLayerListModel::layersChanged, this,
                   &MapPointer::repick_hover);
}

MapPointer::~MapPointer() = default;

void MapPointer::tapAt(QPointF point) {
  if (auto picked = pick_at(point)) {
    selection_.select(*picked);
    Q_EMIT stationTapped();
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
  layers.reserve(view::catalog_layer_table.size() + projects_.layers().size());
  for (const view::CatalogLayerInfo& row : view::catalog_layer_table) {
    if (const view::StationPayload* payload =
            layers_.payload(view::layer_network(row.layer))) {
      layers.emplace_back(view::CatalogPickLayer{
          .payload = *payload, .shown = layers_.shown(), .layer = row.layer});
    }
  }
  for (const ProjectLayer& project : projects_.layers()) {
    if (project.shown) {
      layers.emplace_back(
          view::ProjectPickLayer{.payload = project.data->payload});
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
