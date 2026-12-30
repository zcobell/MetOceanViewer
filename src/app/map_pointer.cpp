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
#include "mov/app/drawn_stations.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

MapPointer::MapPointer(MapPointerParts parts, QObject* parent)
    : QObject{parent},
      camera_{parts.camera},
      sources_{parts.stations},
      set_{parts.compared},
      selection_{parts.selection},
      here_{parts.here} {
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

void MapPointer::tapAt(QPointF point, int modifiers, Press press,
                       int tapCount) {
  const auto picked = pick_at(point);
  const bool shift = (modifiers & int{Qt::ShiftModifier}) != 0;
  if (not picked) {
    if (press == Press::Plain and not shift) {
      selection_.clear();
    }
    return;
  }
  tap(*picked, shift, press, tapCount);
}

void MapPointer::tap(const Picked& picked, bool shift, Press press,
                     int tap_count) {
  const auto& [what, by_letter] = picked;
  if (not by_letter and press == Press::ClosedStations and
      here_.rows()->contains(what)) {
    if (tap_count == 2) {
      here_.open_at(what);  // a double click opened them, and leaves them so
    }
    return;
  }
  if (not by_letter and opens_list(what, shift, tap_count)) {
    here_.open_at(what);
    return;
  }
  if (not shift) {
    selection_.select(what);
    Q_EMIT stationTapped();
  } else if (const auto station = view::selected_station(what)) {
    set_.toggle(*station);
  }
}

bool MapPointer::opens_list(const view::Selected& what, bool shift,
                            int tap_count) const {
  if (tap_count == 2) {
    return false;
  }
  const std::vector<view::Selected> here = here_.around(what);
  if (here.size() < 2) {
    return false;
  }
  if (shift) {
    // Over a station, a mark cannot be what is to be compared.
    const std::vector<view::StationRef> stations =
        core::filter_map(here, [](const view::Selected& other) {
          return view::selected_station(other);
        });
    return std::ranges::any_of(stations,
                               [this](const view::StationRef& ref) {
                                 return set_.slot_of(ref).has_value();
                               }) or
           (not view::selected_station(what) and not stations.empty());
  }
  const std::optional<view::Selected>& selected = selection_.current();
  return selected and std::ranges::contains(here, *selected);
}

void MapPointer::hoverAt(QPointF point) {
  hover_point_ = point;
  set_hovered(hovered_at(point));
}

void MapPointer::hoverExited() {
  hover_point_.reset();
  set_hovered(std::nullopt);
}

void MapPointer::repick_hover() {
  if (hover_point_) {
    set_hovered(hovered_at(*hover_point_));
  }
}

std::optional<view::Selected> MapPointer::hovered_at(QPointF point) const {
  return pick_at(point).transform(
      [](const Picked& picked) { return picked.what; });
}

std::optional<MapPointer::Picked> MapPointer::pick_at(QPointF point) const {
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
  const auto picked = [](bool by_letter) {
    return [by_letter](const view::Selected& what) {
      return Picked{.what = what, .by_letter = by_letter};
    };
  };
  if (const auto lettered = view::pick_letter(letters, *pointer, view->scale)) {
    return lettered.transform(picked(true));
  }
  return view::pick(drawn_layers(sources_), *pointer, view->scale,
                    view::pick_tolerance)
      .transform(picked(false));
}

void MapPointer::set_hovered(std::optional<view::Selected> hovered) {
  if (hovered == hovered_) {
    return;
  }
  hovered_ = std::move(hovered);
  Q_EMIT hoveredChanged();
}

}  // namespace mov::app
