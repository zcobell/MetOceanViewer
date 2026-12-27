// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_pointer.hpp"

#include <QPointF>
#include <algorithm>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/compared_marks.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

MapPointer::MapPointer(const MapCamera& camera, StationSources sources,
                       CompareSet& compared, Selection& selection,
                       QObject* parent)
    : QObject{parent},
      camera_{camera},
      sources_{sources},
      set_{compared},
      selection_{selection} {
  QObject::connect(&camera_, &MapCamera::settled, this,
                   &MapPointer::repick_hover);
  QObject::connect(&sources_.catalogs, &StationLayers::shownChanged, this,
                   &MapPointer::repick_hover);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &MapPointer::repick_hover);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &MapPointer::repick_hover);
  QObject::connect(&set_, &CompareSet::added, this, &MapPointer::repick_hover);
  QObject::connect(&set_, &CompareSet::removed, this,
                   &MapPointer::repick_hover);
  QObject::connect(&set_, &CompareSet::highlightedChanged, this,
                   &MapPointer::repick_hover);
}

MapPointer::~MapPointer() = default;

void MapPointer::tapAt(QPointF point, int modifiers, Press press) {
  const auto picked = pick_at(point);
  if ((modifiers & int{Qt::ShiftModifier}) != 0) {
    if (picked) {
      set_.toggle(*picked);
    }
    return;
  }
  if (not picked) {
    if (press == Press::Plain) {
      selection_.clear();
    }
    return;
  }
  selection_.select(*picked);
  Q_EMIT stationTapped();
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
  // In the order drawn: the highlighted member's lies over the others.
  std::vector<ComparedMark> marks = compared_marks(set_, sources_);
  std::ranges::stable_partition(marks, [this](const ComparedMark& mark) {
    return mark.id != set_.highlighted();
  });
  const auto letters = core::to_vector(
      marks | std::views::transform([](const ComparedMark& mark) {
        return view::CompareLetter{.station = mark.station,
                                   .place = core::to_mercator(mark.at),
                                   .level = mark.level};
      }));
  if (auto lettered = view::pick_letter(letters, *pointer, view->scale)) {
    return lettered;
  }
  const auto& [catalogs, projects] = sources_;
  // Loops: two kinds of layer go into one list.
  std::vector<view::PickLayer> layers;
  layers.reserve(view::catalog_layer_table.size() + projects.layers().size());
  for (const view::CatalogLayerInfo& row : view::catalog_layer_table) {
    if (const view::StationPayload* payload =
            catalogs.payload(view::layer_network(row.layer))) {
      layers.emplace_back(view::CatalogPickLayer{
          .payload = *payload, .shown = catalogs.shown(), .layer = row.layer});
    }
  }
  for (const ProjectLayer& project : projects.layers()) {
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
