// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/map_pointer.hpp"

#include <QPointF>
#include <algorithm>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/compared_marks.hpp"
#include "mov/app/drawn_stations.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/overlap_trial.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

MapPointer::MapPointer(MapPointerParts parts, QObject* parent)
    : QObject{parent},
      camera_{parts.camera},
      sources_{parts.stations},
      set_{parts.compared},
      selection_{parts.selection},
      here_{parts.here},
      trial_{parts.trial} {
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
  std::visit(core::Overloaded{[&](const view::StationRef& station) {
                                tap_station(station, picked->by_letter, shift,
                                            press, tapCount);
                              },
                              // A mark has no series to compare. Nor is it in
                              // the list of what lies here: a station under a
                              // mark is reached by search or by hiding the
                              // marks, a mark in a station's ring from the
                              // legend.
                              [&](const view::MarkRef& mark) {
                                if (not shift) {
                                  selection_.select(mark);
                                  Q_EMIT stationTapped();
                                }
                              }},
             picked->what);
}

void MapPointer::tap_station(const view::StationRef& station, bool by_letter,
                             bool shift, Press press, int tap_count) {
  if (not by_letter and press == Press::ClosedStations and
      here_.rows()->contains(station)) {
    if (tap_count == 2) {
      here_.open_at(station);  // a double click opened them, and leaves them so
    }
    return;
  }
  if (not by_letter and opens_stations(station, shift, tap_count)) {
    here_.open_at(station);
    return;
  }
  if (shift) {
    set_.toggle(station);
    return;
  }
  selection_.select(station);
  Q_EMIT stationTapped();
}

bool MapPointer::opens_stations(const view::StationRef& station, bool shift,
                                int tap_count) const {
  const std::vector<view::StationRef> here = here_.around(station);
  if (here.size() < 2) {
    return false;
  }
  if (trial_.opensOn() == OverlapTrial::OpensOn::FirstClick) {
    return true;
  }
  if (tap_count == 2) {
    return false;
  }
  if (shift) {
    return std::ranges::any_of(here, [this](const view::StationRef& ref) {
      return set_.slot_of(ref).has_value();
    });
  }
  const std::optional<view::StationRef> selected = selection_.station();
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
