// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

/// What a layer of stations is made of (docs/gui-design.md §4.9): the file a
/// user added, as read, with what the map, search and Details need of it.
/// Immutable once built, and shared: the user's settings are StationLayer's.
struct StationContent {
  /// The layer's, which its features and refs name.
  view::LayerId id;
  /// What detection found.
  io::FileType kind;
  /// The stations and their series, as the reader gave them.
  std::shared_ptr<const core::StationTable> table;
  /// The map's features and the pointer's index (view::build_project_payload).
  view::ProjectPayload payload;
  /// The stations as search compares them.
  view::SearchIndex search;
  /// The Data row's facts and Zoom to's box.
  view::ProjectSummary summary;
  /// Each column's lowest and highest value, as the file has them
  /// (view::column_extremes): what the shift's example is made with.
  std::vector<std::optional<view::ColumnExtremes>> extremes;
};

/// A layer of stations and what the user says of it, which always fits its
/// file: only make builds one, and set_series asks the same rules.
class StationLayer {
 public:
  /// Precondition: `data` is not null.
  [[nodiscard]] static std::expected<StationLayer, core::SettingsError> make(
      std::shared_ptr<const StationContent> data, view::LayerRole role,
      view::LayerColor color, view::LineStyle line,
      core::SeriesSettings::Fields series);

  [[nodiscard]] view::LayerId id() const noexcept { return data_->id; }
  /// Never null.
  [[nodiscard]] const std::shared_ptr<const StationContent>& data()
      const& noexcept {
    return data_;
  }
  [[nodiscard]] const std::shared_ptr<const StationContent>& data() const&& =
      delete;
  [[nodiscard]] const view::StationSettings& set() const& noexcept {
    return set_;
  }
  [[nodiscard]] const view::StationSettings& set() const&& = delete;
  /// The stations as set() has them: whatever pairs, compares or draws the
  /// layer's series takes them from here, not from the file's table.
  [[nodiscard]] view::AdjustedTable adjusted() const {
    return {data_->table, set_.series};
  }

  void set_role(view::LayerRole role) noexcept { set_.role = role; }
  void set_color(view::LayerColor color) noexcept { set_.color = color; }
  void set_line(view::LineStyle line) noexcept { set_.line = line; }
  /// Changes nothing when `series` does not fit the file.
  [[nodiscard]] std::expected<void, core::SettingsError> set_series(
      core::SeriesSettings::Fields series);

 private:
  StationLayer(std::shared_ptr<const StationContent> data,
               view::StationSettings set) noexcept
      : data_{std::move(data)}, set_{std::move(set)} {}

  std::shared_ptr<const StationContent> data_;
  view::StationSettings set_;
};

/// A layer of high-water marks (docs/phase6-design.md §4). It has neither a
/// role nor a shift, and its colors are those of its classes.
struct MarkLayer {
  /// Never null.
  std::shared_ptr<const view::MarkContent> data;
  core::ErrorClasses classes;
};

/// One project layer in ProjectLayerListModel: what every layer has, and what
/// its kind does.
struct ProjectLayer {
  /// Of stations, StationLayer::id.
  view::LayerId id;
  /// The file's name at first ("gauges.imeds"); the user may give another.
  QString name;
  bool shown;
  std::variant<StationLayer, MarkLayer> content;
};

/// `layer`'s stations; null for a layer of marks.
[[nodiscard]] const StationLayer* stations_of(const ProjectLayer& layer);

/// Whether each of the layer's series is a predicted tide, as the file says or
/// the user states. Such a line keeps its short dashes, so the layer has no
/// line style to choose (view::pattern_of).
[[nodiscard]] bool only_predictions(const StationLayer& layer);

/// `layer` as pairing needs it; nullopt for a layer of marks. O(columns): it
/// shares the stations. Two that are equal make equal pairs, so make it again
/// for every layersChanged and settingsChanged, and compare
/// (view::PairingInputs).
[[nodiscard]] std::optional<view::PairingLayer> pairing_layer(
    const ProjectLayer& layer);

/// The box that holds all of `layer`; nullopt for an empty one.
[[nodiscard]] std::optional<view::GeoBounds> bounds_of(
    const ProjectLayer& layer);

/// A layer's stations, or what the build threw (out of memory).
using StationContentBuild =
    std::expected<std::shared_ptr<const StationContent>, fetch::Thrown>;

/// The stations of a layer `id` from a file read as `table`. CPU work in the
/// file's size (the payload with its GeoJSON features, the index, the
/// search entries, the extremes): run it on the pool, never on the GUI thread
/// (§3.4 rule 1). Everything the map's source needs of the layer is made here,
/// so a layer that is added is drawn: joining the layers' features cannot fail
/// (ProjectLayerListModel). `table` must not be null.
[[nodiscard]] StationContentBuild build_station_content(
    view::LayerId id, io::FileType kind,
    std::shared_ptr<const core::StationTable> table) noexcept;

}  // namespace mov::app
