// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/stations_here.hpp"

#include <QObject>
#include <QString>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/drawn_stations.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/parting_box.hpp"
#include "mov/view/pick.hpp"

namespace mov::app {

namespace {

[[nodiscard]] GeoPoint point_of(core::Location at) {
  return GeoPoint{.lat = at.lat(), .lon = at.lon()};
}

struct Counts {
  std::ptrdiff_t stations;
  std::ptrdiff_t marks;
};
[[nodiscard]] Counts count_of(const std::vector<StationChoice>& rows) {
  const auto marks = std::ranges::count_if(rows, &StationChoice::is_mark);
  return {.stations = std::ssize(rows) - marks, .marks = marks};
}

/// "2 stations", "1 mark", and of both kinds the two joined by `between`.
[[nodiscard]] QString counted(Counts counts, const QString& between) {
  const auto of = [](std::ptrdiff_t n, const QString& one) {
    return n == 0 ? QString{}
                  : QStringLiteral("%1 %2%3").arg(n).arg(
                        one, n == 1 ? QString{} : QStringLiteral("s"));
  };
  const QString stations = of(counts.stations, QStringLiteral("station"));
  const QString marks = of(counts.marks, QStringLiteral("mark"));
  return stations.isEmpty() or marks.isEmpty() ? stations + marks
                                               : stations + between + marks;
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
  // A mark's label has its error.
  QObject::connect(&sources_.projects, &ProjectLayerListModel::unitsChanged,
                   this, &StationsHere::follow);
}

StationsHere::~StationsHere() = default;

std::vector<view::Selected> StationsHere::around(
    const view::Selected& what) const {
  struct Named {
    view::MarkerHere here;
    /// Empty for a mark: a file's marks are told by their number, and "Mark 10"
    /// comes after "Mark 9".
    QString name;
  };
  std::vector<Named> named = core::to_vector(
      markers_here(camera_, sources_, what) |
      std::views::transform([this](const view::MarkerHere& here) {
        const auto station = view::selected_station(here.what);
        return Named{
            .here = here,
            .name = station ? facts_of(sources_, *station).name : QString{}};
      }));
  std::ranges::sort(named, [](const Named& a, const Named& b) {
    if (a.here.layer != b.here.layer) {
      return a.here.layer < b.here.layer;
    }
    const int by_name = a.name.compare(b.name, Qt::CaseInsensitive);
    return by_name != 0 ? by_name < 0 : a.here.what < b.here.what;
  });
  return core::to_vector(named | std::views::transform([](const Named& n) {
                           return n.here.what;
                         }));
}

void StationsHere::open_at(const view::Selected& what) {
  std::vector<view::Selected> here = around(what);
  const std::optional<view::Selected> selected = selection_.current();
  const bool around_selected =
      selected and std::ranges::contains(here, *selected);
  const view::Selected anchor = around_selected ? *selected : what;
  if (anchor != what) {
    here = around(anchor);
  }
  const auto at = place_of(sources_, anchor);
  if (here.size() < 2 or not at) {
    return;
  }
  close();
  rows_.show(here);
  anchor_ = anchor;
  at_ = point_of(*at);
  around_selected_ = around_selected;
  parting_box_ =
      view::parting_box(core::filter_map(rows_.rows(), &StationChoice::at));
  open_ = true;
  Q_EMIT openChanged();
}

QString StationsHere::heading() const {
  return QStringLiteral("%1 here").arg(
      counted(count_of(rows_.rows()), QStringLiteral(" and ")));
}

QString StationsHere::zoomText() const {
  if (not parting_box_) {
    return {};
  }
  const Counts counts = count_of(rows_.rows());
  return QStringLiteral("Zoom in to these %1")
      .arg(counts.stations != 0 and counts.marks != 0
               ? QString::number(counts.stations + counts.marks)
               : counted(counts, {}));
}

void StationsHere::toggleSelected() {
  if (open_) {
    close();
  } else if (const std::optional<view::Selected> selected =
                 selection_.current()) {
    // A copy: opening may not change it, but nothing here says so.
    open_at(*selected);
  }
}

void StationsHere::close() {
  if (open_) {
    open_ = false;
    Q_EMIT openChanged();
  }
}

void StationsHere::choose(int row) {
  const std::optional<view::Selected> what = rows_.at(row);
  if (not open_ or not what) {
    return;
  }
  close();
  selection_.select(*what);
  Q_EMIT chosen();
}

void StationsHere::toggleCompared(int row) {
  if (const auto station = rows_.station_at(row); open_ and station) {
    set_.toggle(*station);
  }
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
  const std::vector<view::Selected> here = around(*anchor_);
  if (std::ranges::equal(here, rows_.rows(), {}, {}, &StationChoice::what)) {
    rows_.show(here);
  } else {
    close();
  }
}

}  // namespace mov::app
