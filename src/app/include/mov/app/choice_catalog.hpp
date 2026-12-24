// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/io/station_catalog.hpp"

namespace mov::app {

class StationLayers;

/// The catalog that a station's choice is made from (view::start_choice,
/// view::start_member and what relists them), or null before it is
/// installed: only CO-OPS lists there what its stations offer. The Query and
/// the compare set both ask here, so neither looks a network's catalog up
/// itself (decision 105). A second network whose choice needs its catalog:
/// docs/adding-a-network.md step 20.
[[nodiscard]] const io::CoopsCatalog* choice_catalog(
    const StationLayers& layers);

}  // namespace mov::app
