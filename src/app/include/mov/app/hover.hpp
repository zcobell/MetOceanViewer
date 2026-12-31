// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/view/hwm_ref.hpp"

namespace mov::app {

class MapPointer;

/// The station or high-water mark that the user points at without choosing it:
/// under the pointer on the map (MapPointer), or in a scatter plot, there by
/// keys too. The two can point at once, a pointer that rests on the map and a
/// walk through the plot by keys, so what each points at is kept. The whole
/// window shows one, current(), and everyone takes it from here: MapMarks rings
/// it on the map and HwmPlotPanel in the plot, whoever points at it.
///
/// GUI thread.
class Hover : public QObject {
  Q_OBJECT

 public:
  enum class By : std::uint8_t { map, plot };

  /// Follows `pointer`, which must outlive it.
  explicit Hover(const MapPointer& pointer, QObject* parent = nullptr);
  Hover(const Hover&) = delete;
  Hover& operator=(const Hover&) = delete;
  Hover(Hover&&) = delete;
  Hover& operator=(Hover&&) = delete;
  ~Hover() override;

  /// `by` points at `what` now, or at nothing. What the other points at stays.
  void point(By by, const std::optional<view::Selected>& what);

  /// What `by` itself points at.
  [[nodiscard]] const std::optional<view::Selected>& pointed_by(
      By by) const noexcept {
    return by == By::map ? on_map_ : in_plot_;
  }
  /// What the last one to point at something points at; once that one points at
  /// nothing, what the other does.
  [[nodiscard]] const std::optional<view::Selected>& current() const noexcept;

 Q_SIGNALS:
  /// current() is another station or mark, or none.
  void changed();

 private:
  std::optional<view::Selected> on_map_;
  std::optional<view::Selected> in_plot_;
  By last_ = By::map;
};

}  // namespace mov::app
