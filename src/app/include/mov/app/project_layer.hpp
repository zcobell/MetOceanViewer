// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <expected>
#include <memory>

#include "mov/core/station_table.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/search.hpp"

namespace mov::app {

/// What a project layer is made of (docs/gui-design.md §4.9): the file a
/// user added, as read, with what the map, search and Details need of it.
/// Immutable once built; ProjectLayer adds what the user changes.
struct ProjectLayerData {
  /// The file's name, which names the layer ("gauges.imeds").
  QString name;
  /// What detection found.
  io::FileType kind;
  /// The stations and their series, as the reader gave them, and after them
  /// those of core::with_speed_and_direction.
  std::shared_ptr<const core::StationTable> table;
  /// The map's features and the pointer's index (view::build_project_payload).
  view::ProjectPayload payload;
  /// The stations as search compares them.
  view::SearchIndex search;
  /// The Data row's facts and Zoom to's box.
  view::ProjectSummary summary;
};

/// One project layer in ProjectLayerListModel: its id and data, and what
/// the user sets on it (its color, decision 56; whether it is shown).
struct ProjectLayer {
  view::LayerId id;
  view::PaletteSlot slot;
  bool shown;
  std::shared_ptr<const ProjectLayerData> data;
};

/// A layer's data, or what the build threw (out of memory).
using ProjectLayerBuild =
    std::expected<std::shared_ptr<const ProjectLayerData>, fetch::Thrown>;

/// The data of a layer `id` from a file read as `table`. CPU work in the
/// file's size (the payload with its GeoJSON features, the index, the
/// search entries): run it on the pool, never on the GUI thread (§3.4 rule
/// 1). Everything the map's source needs of the layer is made here, so a
/// layer that is added is drawn: joining the layers' features cannot fail
/// (ProjectLayerListModel). `table` must not be null.
[[nodiscard]] ProjectLayerBuild build_project_layer(
    view::LayerId id, QString name, io::FileType kind,
    std::shared_ptr<const core::StationTable> table) noexcept;

}  // namespace mov::app
