// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/member_choice.hpp"

#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// The CO-OPS catalog in use; null before one is installed.
[[nodiscard]] const io::CoopsCatalog* coops_catalog(
    const StationLayers& catalogs) {
  const auto& layer = catalogs.layer<core::provider::Coops>();
  return layer ? layer->catalog.get() : nullptr;
}

}  // namespace

view::MemberChoice start_member(const StationLayers& catalogs,
                                const view::StationRef& station) {
  return view::start_member(station, coops_catalog(catalogs));
}

view::MemberChoice relist_member(const StationLayers& catalogs,
                                 const view::MemberChoice& current) {
  const io::CoopsCatalog* const coops = coops_catalog(catalogs);
  return coops == nullptr ? current : view::relist_member(current, *coops);
}

}  // namespace mov::app
