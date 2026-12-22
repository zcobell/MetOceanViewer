// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/project_layer.hpp"

#include <QString>
#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/search_fold.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station_table.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace

ProjectLayerBuild build_project_layer(
    view::LayerId id, QString name, QString path, io::FileType kind,
    std::shared_ptr<const core::StationTable> table) noexcept {
  auto task = [&]() -> ProjectLayerBuild {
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
    return std::make_shared<const ProjectLayerData>(
        ProjectLayerData{.name = std::move(name),
                         .path = std::move(path),
                         .kind = kind,
                         .table = std::move(table),
                         .payload = std::move(payload),
                         .search = view::SearchIndex{std::move(entries)},
                         .summary = summary});
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> ProjectLayerBuild {
    return std::unexpected{thrown};
  };
  return fetch::guarded(task, on_throw);
}

}  // namespace mov::app
