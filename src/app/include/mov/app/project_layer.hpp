// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station_table.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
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
  /// What detection found; nullopt for a session's layer whose file does not
  /// say, or names a kind that this version does not know.
  std::optional<io::FileType> kind;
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

/// What a layer of high-water marks is made of: its file, as read, with where
/// the marks are. Immutable, and shared: the classes are HwmLayer's.
struct HwmData {
  view::LayerId id;
  view::HwmContent content;
  /// The box around all marks; none for a file without a mark.
  std::optional<view::GeoBounds> bounds;
  /// What the scatter plot needs of all marks together, their number and that
  /// of the wet ones included.
  view::HwmTotals totals;
  /// Point i is mark i.
  core::PointIndex index;

  /// The rest follows from the content.
  friend bool operator==(const HwmData& a, const HwmData& b) {
    return a.id == b.id and a.content == b.content;
  }
};

/// The marks of a layer sorted into classes, or what that threw (out of
/// memory).
using HwmSorted = std::expected<core::Shared<view::HwmPayload>, fetch::Thrown>;
/// Sorts `marks` into `classes`. Linear in the marks, and it writes their
/// features: run it on the pool, since it would stop the window.
[[nodiscard]] HwmSorted sort_marks(const HwmData& marks,
                                   const core::ErrorClasses& classes) noexcept;

/// A layer of high-water marks. It has neither a role nor a shift, and its
/// colors are those of its classes.
///
/// From the file to the map, and what follows:
/// 1. A file becomes discs: AddData reads it with the unit and the classes its
///    form gives, make() builds the layer on the pool, and
///    ProjectLayerListModel joins the features of every such layer into the one
///    source that StationMapStyle draws (view::hwm_source).
/// 2. A click becomes a card: MapPointer asks view::pick, which answers with a
///    view::HwmRef, and Selection holds it. MapMarks draws the ring and the
///    label about it and HwmCard tells it, each from the Selection. HwmWalk
///    selects from the legend instead.
/// 3. Other classes become other colors: HwmClassesForm asks the layer for them
///    (set_classes), sort_marks works on the pool, and the model takes the
///    result (set_payload); the map's source and the legend change in one turn.
///
/// The heights are Lengths, so the display's units change words only. The
/// breaks of the classes are edited in the unit of the file.
class HwmLayer {
 public:
  /// A layer, or what the build threw (out of memory).
  using Build = std::expected<HwmLayer, fetch::Thrown>;

  /// The layer `id` of a file read as `content`: for the pool, as sort_marks
  /// is.
  [[nodiscard]] static Build make(view::LayerId id, view::HwmContent content,
                                  const core::ErrorClasses& classes) noexcept;

  [[nodiscard]] view::LayerId id() const noexcept { return data_->id; }
  [[nodiscard]] const core::Shared<HwmData>& data() const& noexcept {
    return data_;
  }
  [[nodiscard]] const core::Shared<HwmData>& data() const&& = delete;
  /// The classes the user gave the layer: its setting. The payload is still in
  /// the ones before while the pool sorts the marks.
  [[nodiscard]] const core::ErrorClasses& classes() const& noexcept {
    return classes_;
  }
  [[nodiscard]] const core::ErrorClasses& classes() const&& = delete;
  /// What the user chose for the layer's scatter plot.
  [[nodiscard]] const view::HwmPlotSettings& plot_settings() const& noexcept {
    return plot_settings_;
  }
  [[nodiscard]] const view::HwmPlotSettings& plot_settings() const&& = delete;
  /// What the map, the legend, the card, the plot and pick show: the marks as
  /// they were last sorted, by payload().classes().
  [[nodiscard]] const view::HwmPayload& payload() const& noexcept {
    return *payload_;
  }
  [[nodiscard]] const view::HwmPayload& payload() const&& = delete;
  /// The same, to keep.
  [[nodiscard]] const core::Shared<view::HwmPayload>& shared_payload()
      const& noexcept {
    return payload_;
  }
  [[nodiscard]] const core::Shared<view::HwmPayload>& shared_payload() const&& =
      delete;

  void set_classes(const core::ErrorClasses& classes) noexcept {
    classes_ = classes;
  }
  void set_plot_settings(const view::HwmPlotSettings& settings) noexcept {
    plot_settings_ = settings;
  }
  /// Shows `sorted`, of this layer's marks; whether it did: not when the layer
  /// was given other classes since they were sorted.
  [[nodiscard]] bool set_payload(const core::Shared<view::HwmPayload>& sorted);
  /// The classes are again those of the payload.
  void keep_payload_classes() noexcept { classes_ = payload_->classes(); }

  /// Of the same marks with the same settings. The payload follows from them.
  friend bool operator==(const HwmLayer& a, const HwmLayer& b) {
    return a.data_ == b.data_ and a.classes_ == b.classes_ and
           a.plot_settings_ == b.plot_settings_;
  }

 private:
  HwmLayer(const core::Shared<HwmData>& data,
           const core::Shared<view::HwmPayload>& payload) noexcept
      : data_{data}, classes_{payload->classes()}, payload_{payload} {}

  core::Shared<HwmData> data_;
  core::ErrorClasses classes_;
  view::HwmPlotSettings plot_settings_;
  core::Shared<view::HwmPayload> payload_;
};

/// A mark, with its category and the layer it is of. The pointers are valid
/// until the project's layers change.
struct HwmAt {
  const core::HighWaterMark* mark;
  core::HwmCategory category;
  const HwmLayer* layer;
};

/// One project layer in ProjectLayerListModel: what every layer has, and what
/// its kind does.
struct ProjectLayer {
  /// StationLayer::id, or HwmLayer::id.
  view::LayerId id;
  /// The file's name at first ("gauges.imeds"); the user may give another.
  QString name;
  /// The name of the file it came from, without its folder: it stays when the
  /// user gives the layer another name.
  std::string source;
  bool shown;
  std::variant<StationLayer, HwmLayer> content;
};

/// `layer`'s stations; null for a layer of marks.
[[nodiscard]] const StationLayer* stations_of(const ProjectLayer& layer);

/// `layer`'s marks; null for a layer of stations.
[[nodiscard]] const HwmLayer* marks_of(const ProjectLayer& layer);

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
    view::LayerId id, std::optional<io::FileType> kind,
    std::shared_ptr<const core::StationTable> table) noexcept;

}  // namespace mov::app
