// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QPointF>
#include <QtCore/Qt>
#include <QtCore/QtTypes>
#include <optional>

#include "mov/app/station_facts.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareSet;
class MapCamera;
class OverlapTrial;
class Selection;
class StationsHere;

/// What MapPointer asks and tells: each must outlive it.
struct MapPointerParts {
  const MapCamera& camera;
  StationSources stations;
  CompareSet& compared;
  Selection& selection;
  /// Where a tap shows the stations that lie on each other.
  StationsHere& here;
  const OverlapTrial& trial;
};

/// The pointer over the map (docs/gui-design.md §4.1, §5.3, §5.5). The map's
/// TapHandler and HoverHandler pass the pointer's position, in the map item's
/// logical pixels; MapPointer places it on the Mercator plane with the camera's
/// current view (view::mercator_at) and picks among the installed catalog
/// layers and the shown types, and the shown project layers (view::pick, with
/// view::pick_tolerance). A compared station's letter is a target for its
/// station too, and before any marker: it is drawn above them, beside its own
/// and often on another's (view::pick_letter, docs/chart-design.md §7.3). A tap
/// on a station selects it; a tap on empty map clears the selection, which
/// closes Details as its Close does (decision 145), unless its press closed a
/// popover or a menu. A hover on a station makes it hovered(). Nothing is
/// picked before the first view. The handlers take only a passive grab, so what
/// lies over the map decides what reaches it: the shell's cards take the
/// pointer, and a click or hover on one never picks the marker below
/// (test_map_pointer_area.cpp). QML holds no handles: the station is found
/// here, from the position. Registered for QML by ui as the uncreatable type
/// `MapPointer`. GUI thread. Not final: QML's registration derives from it.
class MapPointer : public QObject {
  Q_OBJECT
  /// Whether the pointer is over a station or a mark: the map shows the
  /// pointing hand.
  Q_PROPERTY(bool overStation READ overStation NOTIFY hoveredChanged FINAL)

 public:
  explicit MapPointer(MapPointerParts parts, QObject* parent = nullptr);
  MapPointer(const MapPointer&) = delete;
  MapPointer& operator=(const MapPointer&) = delete;
  MapPointer(MapPointer&&) = delete;
  MapPointer& operator=(MapPointer&&) = delete;
  ~MapPointer() override;

  /// What a tap's press did besides: QML knows, from the window's overlay.
  enum class Press : quint8 {
    /// Nothing.
    Plain,
    /// It closed a popover or a menu, which a press outside them closes.
    ClosedPopup,
    /// It closed the stations here (StationsHere), as a press outside does.
    ClosedStations,
  };
  Q_ENUM(Press)

  /// A tap at `point`: selects the station or the high-water mark there, if any
  /// (in place: it is in view already), then stationTapped(). Where there is
  /// none it clears the selection, unless `press` closed a popup: that press
  /// did what the user meant. With Shift among `modifiers`, as QML hands them
  /// on, it is CompareSet::toggle, or nothing where there is no station, and
  /// the selection stays.
  ///
  /// Where stations lie on each other (view::stations_here), the topmost is
  /// the one picked, and a tap shows them all (StationsHere) instead: on a
  /// marker with the selected station here; with Shift, where one of them is
  /// compared already. OverlapTrial::FirstClick shows them for every tap. The
  /// tap whose press closed them, on one of them, does nothing more: so a tap
  /// shows them and the next one hides them. `tapCount` is 2 for the second tap
  /// of a double click: it never opens what the first did not, nor hides what
  /// that opened.
  ///
  /// A compared station's letter names one station, so a tap on it never means
  /// the others: it selects that station, or with Shift takes it out.
  ///
  /// A mark is not compared, and shows no others: Shift does nothing on one.
  Q_INVOKABLE void tapAt(QPointF point, int modifiers = Qt::NoModifier,
                         Press press = Press::Plain, int tapCount = 1);
  /// The pointer moved to `point` with no button down: the station or mark
  /// there, if any, is hovered().
  Q_INVOKABLE void hoverAt(QPointF point);
  /// The pointer left the map: nothing is hovered.
  Q_INVOKABLE void hoverExited();

  /// The station or mark under the pointer's last position: picked again when
  /// the map settles after moving under a still pointer (MapCamera::settled),
  /// when the shown types change, when a catalog is installed and when the
  /// project layers change, so it never names a station no longer drawn there.
  /// Between a camera change and its settle it may lag the map.
  [[nodiscard]] const std::optional<view::Selected>& hovered() const noexcept {
    return hovered_;
  }
  [[nodiscard]] bool overStation() const noexcept {
    return hovered_.has_value();
  }

 Q_SIGNALS:
  /// hovered() is another station or mark, or none.
  void hoveredChanged();
  /// A tap selected a station or a mark, or found the one selected already (not
  /// a tap that cleared the selection). After Selection::changed(), so
  /// MapMarks::selected() is its mark.
  void stationTapped();

 private:
  struct Picked {
    view::Selected what;
    /// A station by its letter, not by its marker.
    bool by_letter;
  };
  [[nodiscard]] std::optional<Picked> pick_at(QPointF point) const;
  [[nodiscard]] std::optional<view::Selected> hovered_at(QPointF point) const;
  void tap_station(const view::StationRef& station, bool by_letter, bool shift,
                   Press press, int tap_count);
  /// Whether a tap on `station` shows the stations here.
  [[nodiscard]] bool opens_stations(const view::StationRef& station, bool shift,
                                    int tap_count) const;
  void set_hovered(std::optional<view::Selected> hovered);
  /// Picks hovered() again at hover_point_.
  void repick_hover();

  const MapCamera& camera_;
  StationSources sources_;
  CompareSet& set_;
  Selection& selection_;
  StationsHere& here_;
  const OverlapTrial& trial_;
  std::optional<view::Selected> hovered_;
  /// The pointer's last position over the map, while it is over the map.
  std::optional<QPointF> hover_point_;
};

}  // namespace mov::app
