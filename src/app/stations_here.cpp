// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/stations_here.hpp"

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/drawn_stations.hpp"
#include "mov/app/fly_out_layout.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/parting_box.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] GeoPoint point_of(core::Location at) {
  return GeoPoint{.lat = at.lat(), .lon = at.lon()};
}

}  // namespace

StationsHere::StationsHere(const MapCamera& camera, StationSources sources,
                           Selection& selection, CompareSet& compared,
                           QObject* parent)
    : QObject{parent},
      camera_{camera},
      sources_{sources},
      selection_{selection},
      set_{compared},
      rows_{sources, selection, compared} {
  QObject::connect(&camera_, &MapCamera::viewChanged, this,
                   &StationsHere::close);
  QObject::connect(&selection_, &Selection::changed, this,
                   &StationsHere::close);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &StationsHere::follow);
  QObject::connect(&sources_.catalogs, &StationLayers::shownChanged, this,
                   &StationsHere::follow);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &StationsHere::follow);
}

StationsHere::~StationsHere() = default;

std::vector<view::StationRef> StationsHere::around(
    const view::StationRef& station) const {
  struct Named {
    view::StationHere here;
    QString name;
  };
  std::vector<Named> named = core::to_vector(
      stations_here(camera_, sources_, station) |
      std::views::transform([this](const view::StationHere& here) {
        return Named{.here = here, .name = facts_of(sources_, here.ref).name};
      }));
  std::ranges::sort(named, [](const Named& a, const Named& b) {
    if (a.here.layer != b.here.layer) {
      return a.here.layer < b.here.layer;
    }
    const int by_name = a.name.compare(b.name, Qt::CaseInsensitive);
    return by_name != 0 ? by_name < 0 : a.here.ref < b.here.ref;
  });
  return core::to_vector(
      named | std::views::transform([](const Named& n) { return n.here.ref; }));
}

void StationsHere::open_at(const view::StationRef& station) {
  std::vector<view::StationRef> here = around(station);
  const std::optional<view::StationRef>& selected = selection_.current();
  const bool around_selected =
      selected and std::ranges::contains(here, *selected);
  const view::StationRef anchor = around_selected ? *selected : station;
  if (anchor != station) {
    here = around(anchor);
  }
  const auto at = facts_of(sources_, anchor).at;
  if (here.size() < 2 or not at) {
    return;
  }
  close();
  rows_.show(here);
  anchor_ = anchor;
  at_ = point_of(*at);
  around_selected_ = around_selected;
  parting_box_ = view::parting_box(core::filter_map(
      rows_.rows(), [](const StationChoice& row) { return row.facts.at; }));
  open_ = true;
  Q_EMIT openChanged();
}

void StationsHere::toggleSelected() {
  if (open_) {
    close();
  } else if (const auto& selected = selection_.current()) {
    // A copy: opening may not change it, but nothing here says so.
    open_at(view::StationRef{*selected});
  }
}

void StationsHere::close() {
  if (open_) {
    open_ = false;
    Q_EMIT openChanged();
  }
}

void StationsHere::choose(int row) {
  const std::optional<view::StationRef> station = rows_.station_at(row);
  if (not open_ or not station) {
    return;
  }
  close();
  selection_.select(*station);
  Q_EMIT chosen();
}

void StationsHere::toggleCompared(int row) {
  if (const auto station = rows_.station_at(row); open_ and station) {
    set_.toggle(*station);
  }
}

FlyOutLayout StationsHere::flyOut(QPointF at, const QRectF& room) const {
  return FlyOutLayout{rows_.count(), at, room};
}

void StationsHere::zoomIn() {
  if (not open_ or not parting_box_) {
    return;
  }
  const view::GeoBounds box = *parting_box_;
  close();
  Q_EMIT zoomRequested(point_of(box.south_west), point_of(box.north_east));
}

void StationsHere::follow() {
  if (not open_ or not anchor_) {
    return;
  }
  const std::vector<view::StationRef> here = around(*anchor_);
  if (std::ranges::equal(here, rows_.rows(), {}, {}, &StationChoice::ref)) {
    rows_.show(here);
  } else {
    close();
  }
}

}  // namespace mov::app
