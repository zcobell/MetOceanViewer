// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_readout.hpp"

namespace mov::app {

/// The list models of a ChartSurface's frame, which change together
/// (docs/chart-design.md §6.1).
///
/// A frame goes in in three steps, which ChartListModel explains, over all the
/// models at once: stage, commit, announce. Before the first step every row is
/// made (rows_of), since from the first signal on a slot may change the chart.
/// The panes' delegates show the time ticks, the readout, the letters and
/// their value ticks, so the panes are announced last.
///
/// GUI thread.
class FrameModels {
 public:
  using Rows = std::vector<ChartListModel::Row>;

  /// The rows of a drawing.
  struct DrawingRows {
    struct ValueTicks {
      ValueTickListModel* model;
      Rows rows;
    };
    std::vector<ValueTicks> value_ticks;
    Rows ticks;
    Rows letters;
    Rows panes;
  };

  /// The panes' value tick models become children of `owner`.
  explicit FrameModels(QObject& owner) : owner_{&owner} {}

  [[nodiscard]] TimeTickListModel* ticks() noexcept { return &ticks_; }
  [[nodiscard]] LetterListModel* letters() noexcept { return &letters_; }
  [[nodiscard]] PaneListModel* panes() noexcept { return &panes_; }
  [[nodiscard]] ReadoutListModel* readout() noexcept { return &readout_; }

  /// The rows of `drawing`; none for nullptr, no drawing. Makes the value tick
  /// model of a pane that shows for the first time.
  [[nodiscard]] DrawingRows rows_of(const Drawing* drawing);

  /// Says what is about to come or go; the old rows still stand. nullopt
  /// leaves the drawing's models as they are.
  void stage(std::optional<DrawingRows> drawing, Rows readout);
  /// Swaps the staged rows in, without a signal.
  void commit() noexcept;
  /// Says what came, went or changed; the new rows stand.
  void announce();

 private:
  [[nodiscard]] ValueTickListModel* value_ticks_of(std::size_t pane_key);
  void stage(ChartListModel& model, Rows rows);

  QObject* owner_;
  TimeTickListModel ticks_;
  LetterListModel letters_;
  PaneListModel panes_;
  ReadoutListModel readout_;
  /// By pane key, made when a pane first shows; children of owner_. They never
  /// go while it lives, so a delegate that outlives its pane by a moment still
  /// has its model.
  std::vector<ValueTickListModel*> value_ticks_;
  /// The staged models, in the order of their signals.
  std::vector<ChartListModel*> changing_;
};

}  // namespace mov::app
