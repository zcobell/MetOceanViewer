// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/choice_catalog.hpp"

#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::app {

const io::CoopsCatalog* choice_catalog(const StationLayers& layers) {
  const auto& layer = layers.layer<core::provider::Coops>();
  return layer ? layer->catalog.get() : nullptr;
}

}  // namespace mov::app
