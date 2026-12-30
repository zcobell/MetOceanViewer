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
/// keys too. There is one for the whole window, whoever pointed last, and
/// everyone who shows it takes it from here: MapMarks rings it on the map and
/// HwmPlotPanel in the plot, wherever it was pointed at.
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

  /// `by` points at `what` now, or at nothing. Nothing takes away only what
  /// `by` itself pointed at: a pointer that leaves the map does not end a walk
  /// through the plot.
  void point(By by, const std::optional<view::Selected>& what);

  [[nodiscard]] const std::optional<view::Selected>& current() const noexcept {
    return current_;
  }

 Q_SIGNALS:
  /// current() is another station or mark, or none.
  void changed();

 private:
  std::optional<view::Selected> current_;
  By by_ = By::map;
};

}  // namespace mov::app
