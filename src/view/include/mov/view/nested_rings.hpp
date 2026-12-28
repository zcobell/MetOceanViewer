// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <span>
#include <vector>

#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"

/// Which ring each project station has where several layers have a station at
/// one position (docs/phase6-design.md section 2.2). Runs of one mesh have the
/// same station list: their rings would cover each other, so they nest.
namespace mov::view {

/// The rings of `shown`, the layers the map draws, in their order: one
/// LayerRings a layer. Of the layers with a station at one position
/// (ProjectPayload::position_keys) the first has the first ring and each later
/// one the next; of more than RingStep::count, the last ones are drawn. Two
/// stations of one layer at one position have the same ring. O(n log n) in the
/// stations.
[[nodiscard]] std::vector<LayerRings> nest_rings(
    std::span<const ProjectPayload* const> shown);

}  // namespace mov::view
