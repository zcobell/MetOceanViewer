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

namespace {

/// The project layer that has what is selected; nullopt for a catalog's
/// station. Visits, so that another kind to select says whether a layer has it.
[[nodiscard]] std::optional<view::LayerId> layer_of(
    const view::Selected& selected) {
  constexpr core::Overloaded of_station{
      []<io::CatalogProvider P>(const view::CatalogRef<P>&) {
        return std::optional<view::LayerId>{};
      },
      [](const view::ProjectStationRef& ref) {
        return std::optional{ref.layer};
      }};
  return std::visit(
      core::Overloaded{
          [&of_station](const view::StationRef& station) {
            return std::visit(of_station, station);
          },
          [](const view::HwmRef& mark) { return std::optional{mark.layer}; }},
      selected);
}

}  // namespace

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
  if (current_ and layer_of(*current_) == layer) {
    clear();
  }
}

void Selection::forget_layers() {
  if (current_ and layer_of(*current_)) {
    clear();
  }
}

}  // namespace mov::app
