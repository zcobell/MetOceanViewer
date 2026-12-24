// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <optional>

#include "mov/core/units.hpp"
#include "mov/view/scale_bar.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::app {

class DisplaySetting;

/// The map's scale bar (docs/gui-design.md §5.6): QML measures the ground
/// distance across the room the bar has, where it sits (the map's
/// toCoordinate at both ends, then distanceTo), and calls measure() on
/// every change of the view; the bar is view::scale_bar of it in the
/// units set (DisplaySetting), and follows their change without a new
/// measure.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `MapScale`.
/// Not final: QML's registration derives from it.
class MapScale : public QObject {
  Q_OBJECT
  /// Whether there is a bar: false before the first measure, or for a
  /// measure that is no distance (an end off the map).
  Q_PROPERTY(bool shown READ shown NOTIFY changed FINAL)
  /// The bar's length in pixels, at most the room measured; 0 with no bar.
  Q_PROPERTY(double barWidth READ barWidth NOTIFY changed FINAL)
  /// The bar's distance: "50 km", "200 ft"; empty with no bar.
  Q_PROPERTY(QString label READ label NOTIFY changed FINAL)

 public:
  /// `display` gives the units; it must outlive this object.
  explicit MapScale(const DisplaySetting& display, QObject* parent = nullptr);
  MapScale(const MapScale&) = delete;
  MapScale& operator=(const MapScale&) = delete;
  MapScale(MapScale&&) = delete;
  MapScale& operator=(MapScale&&) = delete;
  ~MapScale() override;

  /// The ground distance across `widthPx` pixels of the map is
  /// `spanMeters`. NaN (an end off the map), a negative or an infinite
  /// value gives no bar.
  Q_INVOKABLE void measure(double spanMeters, double widthPx);

  [[nodiscard]] const std::optional<view::ScaleBar>& bar() const noexcept {
    return bar_;
  }
  [[nodiscard]] bool shown() const noexcept { return bar_.has_value(); }
  [[nodiscard]] double barWidth() const noexcept;
  [[nodiscard]] QString label() const;

 Q_SIGNALS:
  void changed();

 private:
  struct Measured {
    core::Length span;
    view::Pixels room;
  };

  /// The bar of the last measure in the current units; changed() if it
  /// differs.
  void update();

  const DisplaySetting* display_;
  std::optional<Measured> measured_;
  std::optional<view::ScaleBar> bar_;
};

}  // namespace mov::app
