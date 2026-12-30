// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/project_layer.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/search_fold.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {

std::expected<StationLayer, core::SettingsError> StationLayer::make(
    std::shared_ptr<const StationContent> data, view::LayerRole role,
    view::LayerColor color, view::LineStyle line,
    core::SeriesSettings::Fields series) {
  return core::SeriesSettings::make(data->table->schema(), std::move(series))
      .transform([&](core::SeriesSettings settings) {
        return StationLayer{
            std::move(data),
            view::StationSettings{.role = role,
                                  .color = color,
                                  .line = line,
                                  .series = std::move(settings)}};
      });
}

std::expected<void, core::SettingsError> StationLayer::set_series(
    core::SeriesSettings::Fields series) {
  return core::SeriesSettings::make(data_->table->schema(), std::move(series))
      .transform([this](core::SeriesSettings settings) {
        set_.series = std::move(settings);
      });
}

bool only_predictions(const StationLayer& layer) {
  return std::ranges::all_of(
      core::stated_schema(layer.data()->table->schema(), layer.set().series),
      [](const core::SeriesMeta& meta) {
        return meta.quantity() ==
               core::QuantityId{core::Quantity::water_level_prediction};
      });
}

const StationLayer* stations_of(const ProjectLayer& layer) {
  return std::get_if<StationLayer>(&layer.content);
}

std::optional<view::PairingLayer> pairing_layer(const ProjectLayer& layer) {
  const StationLayer* const stations = stations_of(layer);
  if (stations == nullptr) {
    return std::nullopt;
  }
  const std::shared_ptr<const StationContent>& data = stations->data();
  return view::PairingLayer{
      .id = layer.id,
      .role = stations->set().role,
      .shown = layer.shown,
      // The payload within the content, which it keeps.
      .placed = {
          stations->adjusted(),
          std::shared_ptr<const view::ProjectPayload>{data, &data->payload}}};
}

std::optional<view::GeoBounds> bounds_of(const ProjectLayer& layer) {
  return std::visit(
      core::Overloaded{[](const StationLayer& stations) {
                         return stations.data()->summary.bounds;
                       },
                       [](const MarkLayer& marks) {
                         return view::summarize(*marks.data).bounds;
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
