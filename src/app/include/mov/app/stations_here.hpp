// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <optional>
#include <vector>

#include "mov/app/fly_out_layout.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareSet;
class MapCamera;
class Selection;

/// The stations that lie on each other at one point of the map, while the user
/// picks one of them (docs/gui-design.md §5.5, decision 154): the list and the
/// fly-out both show `rows`, and ask here for what a row does. MapPointer opens
/// it, by its rules for a tap, and so does the selected station's label.
///
/// It closes by itself when the map moves (MapCamera::viewChanged), as the
/// markers may no longer lie on each other; when the selection changes; and
/// when a catalog, the shown types or the project layers change which stations
/// are here. Closed, it keeps its rows: MapPointer asks whether a tap was on
/// one of those a press has just closed.
///
/// Registered for QML by ui as the uncreatable type `StationsHere`. GUI thread.
/// Not final: QML's registration derives from it.
class StationsHere : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool open READ isOpen NOTIFY openChanged FINAL)
  /// By layer from the top as drawn, then by name, then by id.
  Q_PROPERTY(mov::app::StationChoices* rows READ rows CONSTANT FINAL)
  /// Where they are: the selected station's place, or, when that is not one of
  /// them, the picked one's. For these two, read them once it is open.
  Q_PROPERTY(mov::app::GeoPoint at READ at NOTIFY openChanged FINAL)
  Q_PROPERTY(bool aroundSelected READ aroundSelected NOTIFY openChanged FINAL)
  /// Zooming in would part them (view::parting_box).
  Q_PROPERTY(bool zoomParts READ zoomParts NOTIFY openChanged FINAL)

 public:
  /// Each reference must outlive the object.
  StationsHere(const MapCamera& camera, StationSources sources,
               Selection& selection, CompareSet& compared,
               QObject* parent = nullptr);
  StationsHere(const StationsHere&) = delete;
  StationsHere& operator=(const StationsHere&) = delete;
  StationsHere(StationsHere&&) = delete;
  StationsHere& operator=(StationsHere&&) = delete;
  ~StationsHere() override;

  /// The stations on `station`'s marker now, itself among them.
  [[nodiscard]] std::vector<view::StationRef> around(
      const view::StationRef& station) const;

  /// Opens with the stations here: on the selected station's marker if that is
  /// one of those on `station`'s, else on `station`'s. Nothing for fewer than
  /// two.
  void open_at(const view::StationRef& station);
  /// The selected station's label was pressed: opens, or closes if open.
  Q_INVOKABLE void toggleSelected();
  Q_INVOKABLE void close();

  /// Closes, selects the station of `row` where it is, and emits chosen().
  Q_INVOKABLE void choose(int row);
  /// Adds the station of `row` to the compare set, or takes it out; stays open.
  Q_INVOKABLE void toggleCompared(int row);
  /// Where the discs of the fly-out go: about `at`, their point on the map, in
  /// `room`, the part of the map no card covers.
  Q_INVOKABLE [[nodiscard]] mov::app::FlyOutLayout flyOut(
      QPointF at, const QRectF& room) const;
  /// Closes and asks the map to fly in, where that parts them.
  Q_INVOKABLE void zoomIn();

  [[nodiscard]] bool isOpen() const noexcept { return open_; }
  [[nodiscard]] StationChoices* rows() noexcept { return &rows_; }
  [[nodiscard]] GeoPoint at() const noexcept { return at_; }
  [[nodiscard]] bool aroundSelected() const noexcept {
    return around_selected_;
  }
  [[nodiscard]] bool zoomParts() const noexcept {
    return parting_box_.has_value();
  }

 Q_SIGNALS:
  void openChanged();
  /// choose() selected a station: the map treats it as one tapped on it
  /// (MapPointer::stationTapped).
  void chosen();
  /// The map flies to the box, as for a project layer
  /// (ProjectLayerListModel::zoomRequested).
  void zoomRequested(mov::app::GeoPoint southWest,
                     mov::app::GeoPoint northEast);

 private:
  /// What is drawn changed: closes unless the same stations are here.
  void follow();

  const MapCamera& camera_;
  StationSources sources_;
  Selection& selection_;
  CompareSet& set_;
  StationChoices rows_;
  /// The station whose marker the others lie on, while open.
  std::optional<view::StationRef> anchor_;
  GeoPoint at_;
  bool open_ = false;
  bool around_selected_ = false;
  std::optional<view::GeoBounds> parting_box_;
};

}  // namespace mov::app
