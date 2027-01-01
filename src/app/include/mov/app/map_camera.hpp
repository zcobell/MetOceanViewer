// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QRectF>
#include <chrono>
#include <memory>
#include <optional>

#include "mov/app/geo_point.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/view_box.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/camera_view.hpp"

namespace mov::app {

class SettingsStore;

/// What the map shows (docs/gui-design.md §5.4). QML calls setPosition and
/// setView on every change of the map's center, zoom or size; the camera
/// keeps the view it derives (view::camera_view) for the pointer's picks,
/// emits viewChanged(), and settled() once the view has stood still for
/// settle_delay, for the work that is not worth redoing on every frame of a pan
/// (the in-view counts).
///
/// It also remembers where the map looks (§4.10 `state/camera`, §5.6): the
/// map opens at `startCenter` and `startZoomLevel`, the position the
/// settings held when the camera was made, and the position QML last gave
/// is stored in the settings each time the view settles, and once more by
/// the destructor (a move just before quit). Reset returns to
/// `homeCenter` and `homeZoomLevel` (view::home_camera).
///
/// It says where a move that shows a station takes the map, clear of the
/// cards over it (centerFor, nearestCenterFor; docs/chart-design.md §7.1).
///
/// Registered for QML by ui as the uncreatable type `MapCamera`. GUI
/// thread. Not final: QML's registration derives from it.
class MapCamera : public QObject {
  Q_OBJECT
  /// Where the map opens: the remembered center and zoom level.
  Q_PROPERTY(mov::app::GeoPoint startCenter READ startCenter CONSTANT FINAL)
  Q_PROPERTY(double startZoomLevel READ startZoomLevel CONSTANT FINAL)
  /// Where Reset (the button, Home) takes the map.
  Q_PROPERTY(mov::app::GeoPoint homeCenter READ homeCenter CONSTANT FINAL)
  Q_PROPERTY(double homeZoomLevel READ homeZoomLevel CONSTANT FINAL)

 public:
  /// How long the view stands still before settled().
  static constexpr std::chrono::milliseconds settle_delay{150};

  /// `timers` makes the settle timer; it may go before the camera.
  /// `settings` holds the remembered position; it must outlive the camera,
  /// whose destructor stores the last position there.
  MapCamera(TimerSource& timers, SettingsStore& settings,
            QObject* parent = nullptr);
  MapCamera(const MapCamera&) = delete;
  MapCamera& operator=(const MapCamera&) = delete;
  MapCamera(MapCamera&&) = delete;
  MapCamera& operator=(MapCamera&&) = delete;
  ~MapCamera() override;

  /// The map's new view. A box that makes no view (a corner off the map, an
  /// empty window) is ignored, and the last view stays. The same view again
  /// changes nothing; another one (re)starts the settle timer.
  Q_INVOKABLE void setView(const mov::app::ViewBox& box);

  /// The map's center and zoom level (Map.center, Map.zoomLevel), stored
  /// in the settings at the next settled(). Another position than the last
  /// (re)starts the settle timer, as setView does; the same one, or one
  /// that is not a position (view::CameraPosition::make refuses it), is
  /// ignored.
  Q_INVOKABLE void setPosition(const mov::app::GeoPoint& center,
                               double zoomLevel);

  /// Takes the map to `position`, which a session has: moveRequested(). A map
  /// that is made later opens there.
  void go_to(const view::CameraPosition& position);
  /// Where the map is, or opens.
  [[nodiscard]] view::CameraPosition position() const noexcept {
    return position_.value_or(start_);
  }
  /// Whether the settings are to have where the map is. Not while a session is
  /// open, which keeps its own.
  void set_remembering(bool remembering) noexcept {
    remembering_ = remembering;
  }
  [[nodiscard]] bool remembering() const noexcept { return remembering_; }

  /// Where a map made now opens: the position setPosition last took, else
  /// the start. A map made again (a switch to or from Mapbox, §5.1) opens
  /// where the last one was.
  Q_INVOKABLE [[nodiscard]] mov::app::GeoPoint openingCenter() const noexcept;
  Q_INVOKABLE [[nodiscard]] double openingZoomLevel() const noexcept;

  /// The center of a flight to `station` that zooms the map in by
  /// `levelsIn` (out when negative) and shows the station in the middle
  /// of `freeMap`, the part of the map no card covers, in its pixels
  /// (view::center_for). `station` itself, the middle of the map, before
  /// the first view, for no position and for a zoom no map has.
  Q_INVOKABLE [[nodiscard]] mov::app::GeoPoint centerFor(
      const mov::app::GeoPoint& station, const QRectF& freeMap,
      double levelsIn) const;
  /// The center the least pan that brings `station` into `freeMap` gives
  /// the map (view::nearest_center_for): the present one when the station
  /// is there already or nothing is free. The opening one before the first
  /// view and for no position.
  Q_INVOKABLE [[nodiscard]] mov::app::GeoPoint nearestCenterFor(
      const mov::app::GeoPoint& station, const QRectF& freeMap) const;

  [[nodiscard]] GeoPoint startCenter() const noexcept;
  [[nodiscard]] double startZoomLevel() const noexcept {
    return start_.zoom_level();
  }
  [[nodiscard]] GeoPoint homeCenter() const noexcept;
  [[nodiscard]] double homeZoomLevel() const noexcept {
    return home_.zoom_level();
  }

  /// The latest view, or nullopt before the first.
  [[nodiscard]] const std::optional<view::CameraView>& current()
      const noexcept {
    return current_;
  }
  /// The view of the last settled(), or nullopt before the first.
  [[nodiscard]] const std::optional<view::CameraView>& settled_view()
      const noexcept {
    return settled_;
  }

 Q_SIGNALS:
  /// current() is another view: on every step of a pan or a zoom.
  void viewChanged();
  /// The view has not changed for settle_delay: settled_view() is it.
  void settled();
  /// The map should go to `center` and `zoomLevel` (go_to).
  void moveRequested(mov::app::GeoPoint center, double zoomLevel);

 private:
  void settle();
  /// Stores position_, if any, in the settings.
  void remember();

  SettingsStore* settings_;
  view::CameraPosition start_;
  view::CameraPosition home_;
  /// The last position setPosition took, stored at the next settle.
  std::optional<view::CameraPosition> position_;
  bool remembering_ = true;
  std::optional<view::CameraView> current_;
  std::optional<view::CameraView> settled_;
  std::unique_ptr<Timer> settle_timer_;
};

}  // namespace mov::app
