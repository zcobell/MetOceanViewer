// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection.hpp"

#include <optional>
#include <utility>
#include <variant>

#include "mov/view/layer_id.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

Selection::~Selection() = default;

void Selection::select(view::Selected ref, Reveal reveal) {
  if (current_ != ref) {
    current_ = std::move(ref);
    Q_EMIT changed();
  }
  if (reveal == Reveal::fly_to) {
    Q_EMIT revealRequested();
  }
}

void Selection::clear() {
  if (not current_) {
    return;
  }
  current_.reset();
  Q_EMIT changed();
}

void Selection::forget_layer(view::LayerId layer) {
  const std::optional<view::StationRef> selected = station();
  const auto* const project =
      selected ? std::get_if<view::ProjectStationRef>(&*selected) : nullptr;
  const std::optional<view::MarkRef> of_marks = mark();
  if ((project != nullptr and project->layer == layer) or
      (of_marks and of_marks->layer == layer)) {
    clear();
  }
}

}  // namespace mov::app
