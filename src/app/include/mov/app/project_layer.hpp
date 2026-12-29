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
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/mark_payload.hpp"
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
      view::LayerColor color, core::SeriesSettings::Fields series);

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

  void set_role(view::LayerRole role) noexcept { set_.role = role; }
  void set_color(view::LayerColor color) noexcept { set_.color = color; }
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

/// What a layer of high-water marks is made of: its file, as read, with where
/// the marks are. Immutable, and shared: the classes are MarkLayer's.
struct MarkData {
  view::LayerId id;
  view::MarkContent content;
  view::MarkSummary summary;
  /// Point i is mark i.
  core::PointIndex index;
};

/// A layer of high-water marks (docs/phase6-design.md §4). It has neither a
/// role nor a shift, and its colors are those of its classes. A value: other
/// classes are another MarkLayer of the same marks.
class MarkLayer {
 public:
  /// A layer, or what the build threw (out of memory).
  using Build = std::expected<MarkLayer, fetch::Thrown>;

  /// The layer `id` of a file read as `content`. CPU work in the marks, as is
  /// classified: run both on the pool, never on the GUI thread (§3.4 rule 1).
  [[nodiscard]] static Build make(view::LayerId id, view::MarkContent content,
                                  core::ErrorClasses classes) noexcept;
  /// The same marks in other classes.
  [[nodiscard]] Build classified(core::ErrorClasses classes) const noexcept;

  [[nodiscard]] view::LayerId id() const noexcept { return data_->id; }
  /// Never null.
  [[nodiscard]] const std::shared_ptr<const MarkData>& data() const& noexcept {
    return data_;
  }
  [[nodiscard]] const std::shared_ptr<const MarkData>& data() const&& = delete;
  /// The marks' classes, their counts and their features on the map.
  [[nodiscard]] const view::MarkPayload& payload() const& noexcept {
    return *payload_;
  }
  [[nodiscard]] const view::MarkPayload& payload() const&& = delete;

 private:
  MarkLayer(std::shared_ptr<const MarkData> data,
            std::shared_ptr<const view::MarkPayload> payload) noexcept
      : data_{std::move(data)}, payload_{std::move(payload)} {}

  std::shared_ptr<const MarkData> data_;
  std::shared_ptr<const view::MarkPayload> payload_;
};

/// One project layer in ProjectLayerListModel: what every layer has, and what
/// its kind does.
struct ProjectLayer {
  /// StationLayer::id, or MarkLayer::id.
  view::LayerId id;
  /// The file's name at first ("gauges.imeds"); the user may give another.
  QString name;
  bool shown;
  std::variant<StationLayer, MarkLayer> content;
};

/// `layer`'s stations; null for a layer of marks.
[[nodiscard]] const StationLayer* stations_of(const ProjectLayer& layer);

/// `layer`'s marks; null for a layer of stations.
[[nodiscard]] const MarkLayer* marks_of(const ProjectLayer& layer);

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
