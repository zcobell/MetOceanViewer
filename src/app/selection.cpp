// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection.hpp"

#include <optional>
#include <variant>

#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

Selection::~Selection() = default;

void Selection::select(const view::StationRef& ref, Reveal reveal) {
  if (current_ != ref) {
    current_ = ref;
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
  const auto* const project =
      current_ ? std::get_if<view::ProjectStationRef>(&*current_) : nullptr;
  if (project != nullptr and project->layer == layer) {
    clear();
  }
}

}  // namespace mov::app
