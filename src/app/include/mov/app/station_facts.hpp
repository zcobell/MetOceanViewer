// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>
#include <string_view>

#include "mov/core/geo.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class StationLayers;
class ProjectLayerListModel;

/// The source token of a project station, beside the providers' tokens
/// (core::to_token: "noaa_coops", "usgs", "ndbc"): Tokens.sourceColor
/// colors it from the project palette.
inline constexpr std::string_view project_source_token = "project";

/// What the app shows of any station, whatever holds it: a provider's
/// installed catalog or a project layer (decision 105: one place to ask,
/// not a switch per consumer). The map's label (MapMarks), search,
/// favorites and recents rows (StationSearch) and the Details header all
/// read it.
struct StationFacts {
  /// Its name; its id when it has none.
  QString name;
  /// Its id as its source writes it.
  QString id;
  /// Its source's token: a provider's, or project_source_token.
  QString source;
  /// Its source's name: "NOAA CO-OPS", or the project layer's name.
  QString source_label;
  /// Its first station type's label ("Water level"), or the project
  /// file's kind ("IMEDS"); empty when unknown.
  QString type;
  /// A project station's layer color; none for a catalog station.
  std::optional<view::PaletteSlot> slot;
  /// Where it is; none when its source does not hold it (a catalog not
  /// installed yet, or that lacks the station; a removed project layer).
  std::optional<core::Location> at;
  friend bool operator==(const StationFacts&, const StationFacts&) = default;
};

/// Where stations come from: the installed catalogs and the project
/// layers. Both must outlive what holds this.
struct StationSources {
  const StationLayers& catalogs;
  const ProjectLayerListModel& projects;
};

/// `ref`'s facts from what `catalogs` and `projects` hold now. A station
/// they do not hold keeps its id and its source's token and label (a
/// removed project layer: neither), with no name of its own and no place.
[[nodiscard]] StationFacts facts_of(const StationLayers& catalogs,
                                    const ProjectLayerListModel& projects,
                                    const view::StationRef& ref);

/// The same, from `sources`.
[[nodiscard]] inline StationFacts facts_of(StationSources sources,
                                           const view::StationRef& ref) {
  return facts_of(sources.catalogs, sources.projects, ref);
}

}  // namespace mov::app
