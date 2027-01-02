// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_frame_models.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"

namespace mov::app {

FrameModels::DrawingRows FrameModels::rows_of(const Drawing* drawing) {
  DrawingRows rows;
  if (drawing == nullptr) {
    return rows;
  }
  rows.value_ticks.reserve(drawing->panes.size());
  // A loop: value_ticks_of makes the model of a new pane.
  for (const PaneDrawing& pane : drawing->panes) {
    rows.value_ticks.push_back({.model = value_ticks_of(pane.key),
                                .rows = ValueTickListModel::rows(pane.ticks)});
  }
  rows.ticks = TimeTickListModel::rows(drawing->ticks);
  rows.letters = LetterListModel::rows(line_letters(*drawing));
  rows.panes = PaneListModel::rows(drawing->panes, value_ticks_);
  return rows;
}

void FrameModels::stage(std::optional<DrawingRows> drawing, Rows readout) {
  changing_.clear();
  if (drawing) {
    for (DrawingRows::ValueTicks& pane : drawing->value_ticks) {
      stage(*pane.model, std::move(pane.rows));
    }
    stage(ticks_, std::move(drawing->ticks));
    stage(letters_, std::move(drawing->letters));
  }
  stage(readout_, std::move(readout));
  if (drawing) {
    stage(panes_, std::move(drawing->panes));
  }
}

void FrameModels::stage(ChartListModel& model, Rows rows) {
  model.stage(std::move(rows));
  changing_.push_back(&model);
}

void FrameModels::commit() noexcept {
  for (ChartListModel* const model : changing_) {
    model->commit();
  }
}

void FrameModels::announce() {
  for (ChartListModel* const model : changing_) {
    model->announce();
  }
}

ValueTickListModel* FrameModels::value_ticks_of(std::size_t pane_key) {
  if (pane_key >= value_ticks_.size()) {
    value_ticks_.resize(pane_key + 1, nullptr);
  }
  if (value_ticks_[pane_key] == nullptr) {
    // Its parent, owner_, deletes it.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    value_ticks_[pane_key] = new ValueTickListModel{owner_};
  }
  return value_ticks_[pane_key];
}

}  // namespace mov::app
