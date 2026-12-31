// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/selection.hpp"

#include <optional>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

Selection::~Selection() = default;

void Selection::select(view::Selected ref, Reveal reveal) {
  restore(std::move(ref));
  Q_EMIT chosen();
  if (reveal == Reveal::fly_to) {
    Q_EMIT revealRequested();
  }
}

void Selection::restore(view::Selected ref) {
  if (current_ != ref) {
    current_ = std::move(ref);
    Q_EMIT changed();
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
  // Visits, so that another kind to select says whether a layer has it.
  constexpr core::Overloaded layer_of_station{
      []<io::CatalogProvider P>(const view::CatalogRef<P>&) {
        return std::optional<view::LayerId>{};
      },
      [](const view::ProjectStationRef& ref) {
        return std::optional{ref.layer};
      }};
  constexpr core::Overloaded layer_of{
      [layer_of_station](const view::StationRef& station) {
        return std::visit(layer_of_station, station);
      },
      [](const view::HwmRef& mark) { return std::optional{mark.layer}; }};
  if (current_ and std::visit(layer_of, *current_) == layer) {
    clear();
  }
}

}  // namespace mov::app
