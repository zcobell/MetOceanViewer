// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/project_layer.hpp"

#include <cassert>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/search_fold.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

std::expected<StationLayer, core::SettingsError> StationLayer::make(
    std::shared_ptr<const StationContent> data, view::LayerRole role,
    view::LayerColor color, core::SeriesSettings::Fields series) {
  return core::SeriesSettings::make(data->table->schema(), std::move(series))
      .transform([&](core::SeriesSettings settings) {
        return StationLayer{
            std::move(data),
            view::StationSettings{
                .role = role, .color = color, .series = std::move(settings)}};
      });
}

std::expected<void, core::SettingsError> StationLayer::set_series(
    core::SeriesSettings::Fields series) {
  return core::SeriesSettings::make(data_->table->schema(), std::move(series))
      .transform([this](core::SeriesSettings settings) {
        set_.series = std::move(settings);
      });
}

const StationLayer* stations_of(const ProjectLayer& layer) {
  return std::get_if<StationLayer>(&layer.content);
}

const MarkLayer* marks_of(const ProjectLayer& layer) {
  return std::get_if<MarkLayer>(&layer.content);
}

MarksSorted sort_marks(const MarkData& marks,
                       const core::ErrorClasses& classes) noexcept {
  auto task = [&]() -> MarksSorted {
    return core::Shared{
        view::hwm_payload(marks.id, marks.content.marks, classes)};
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> MarksSorted {
    return std::unexpected{thrown};
  };
  return fetch::guarded(task, on_throw);
}

MarkLayer::Build MarkLayer::make(view::LayerId id, view::MarkContent content,
                                 const core::ErrorClasses& classes) noexcept {
  auto task = [&]() -> Build {
    core::PointIndex index = core::PointIndex::build(core::to_vector(
        content.marks | std::views::transform(&core::HighWaterMark::location)));
    const view::MarkSummary summary = view::summarize(content);
    const core::Shared data{MarkData{.id = id,
                                     .content = std::move(content),
                                     .summary = summary,
                                     .index = std::move(index)}};
    return sort_marks(*data, classes)
        .transform([&data](core::Shared<view::MarkPayload> sorted) {
          return MarkLayer{data, std::move(sorted)};
        });
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> Build {
    return std::unexpected{thrown};
  };
  return fetch::guarded(task, on_throw);
}

bool MarkLayer::set_payload(core::Shared<view::MarkPayload> sorted) {
  assert(sorted->layer() == id());
  if (sorted->classes() != classes_) {
    return false;
  }
  payload_ = std::move(sorted);
  return true;
}

std::optional<view::GeoBounds> bounds_of(const ProjectLayer& layer) {
  return std::visit(core::Overloaded{[](const StationLayer& stations) {
                                       return stations.data()->summary.bounds;
                                     },
                                     [](const MarkLayer& marks) {
                                       return marks.data()->summary.bounds;
                                     }},
                    layer.content);
}

StationContentBuild build_station_content(
    view::LayerId id, io::FileType kind,
    std::shared_ptr<const core::StationTable> table) noexcept {
  auto task = [&]() -> StationContentBuild {
    const core::StationTable& stations = *table;
    std::vector<core::Location> locations;
    std::vector<view::SearchEntry> entries;
    locations.reserve(stations.size());
    entries.reserve(stations.size());
    for (const core::StationIndex i : stations.stations()) {
      const core::FileStation& station = stations.station(i);
      locations.push_back(station.location);
      entries.push_back(view::SearchEntry{
          .ref = view::ProjectStationRef{.layer = id,
                                         .station = static_cast<std::uint32_t>(
                                             i.value())},
          .id = fold_for_search(to_qstring(station.id.view())),
          .id_alias = {},
          .name = fold_for_search(to_qstring(station.name.view())),
          .location = station.location});
    }
    // build_project_payload throws past PointIndex::max_size, so every
    // position above fits the ref's 32 bits once it has returned.
    view::ProjectPayload payload = view::build_project_payload(id, locations);
    const view::ProjectSummary summary = view::summarize(stations);
    auto extremes = view::column_extremes(stations);
    return std::make_shared<const StationContent>(
        StationContent{.id = id,
                       .kind = kind,
                       .table = std::move(table),
                       .payload = std::move(payload),
                       .search = view::SearchIndex{std::move(entries)},
                       .summary = summary,
                       .extremes = std::move(extremes)});
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> StationContentBuild {
    return std::unexpected{thrown};
  };
  return fetch::guarded(task, on_throw);
}

}  // namespace mov::app
