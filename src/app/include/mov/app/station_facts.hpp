// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>
#include <string_view>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class StationLayers;
class ProjectLayerListModel;
class SavedAnswers;

/// The source token of a project station, beside the providers' tokens
/// (core::to_token: "noaa_coops", "usgs", "ndbc"). The one spelling in
/// C++; QML's is Tokens.projectSource, which test_tokens pins to it.
inline constexpr std::string_view project_source_token = "project";

/// A catalog provider's station.
struct CatalogSource {
  core::DataSource provider;
  friend constexpr bool operator==(CatalogSource, CatalogSource) = default;
};

/// A project layer's station: its layer's palette slot, none once the
/// layer is gone.
struct ProjectSource {
  std::optional<view::PaletteSlot> slot;
  friend constexpr bool operator==(const ProjectSource&,
                                   const ProjectSource&) = default;
};

/// Where a station comes from: the one place to ask whether it is a
/// project station.
using StationSource = std::variant<CatalogSource, ProjectSource>;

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
  StationSource source;
  /// Its source's token (a provider's, or project_source_token): the
  /// key of Tokens.sourceStyle, the badge's color and glyph.
  QString token;
  /// Its source's name: "NOAA CO-OPS", or the project layer's file name.
  QString label;
  /// Its first station type's label ("Water level"), or the project
  /// file's kind ("IMEDS"); empty when unknown.
  QString type;
  /// Where it is; none when its source does not hold it (a catalog not
  /// installed yet, or that lacks the station; a removed project layer).
  std::optional<core::Location> at;
  friend bool operator==(const StationFacts&, const StationFacts&) = default;

  [[nodiscard]] bool from_project() const noexcept {
    return std::holds_alternative<ProjectSource>(source);
  }
  /// The palette slot's index of a project station whose layer is there;
  /// 0 otherwise (the badge's color: Tokens.sourceStyle reads it only for
  /// a project).
  [[nodiscard]] int palette_index() const noexcept {
    const auto* project = std::get_if<ProjectSource>(&source);
    return project != nullptr and project->slot
               ? static_cast<int>(project->slot->index())
               : 0;
  }
};

/// Where stations come from: the installed catalogs, the project layers, and
/// the open session's answers. Each must outlive what holds this.
struct StationSources {
  const StationLayers& catalogs;
  const ProjectLayerListModel& projects;
  /// For a station that no installed catalog holds, or not yet; null without
  /// sessions.
  const SavedAnswers* answers = nullptr;
};

/// `ref`'s facts from what `sources` hold now. A catalog station its catalog
/// does not hold has the name and place that the session saved, and without
/// those its id as its name and no place; it keeps its source's token and
/// label. A station of a removed project layer keeps only the project token (no
/// id, name, label, slot or place).
[[nodiscard]] StationFacts facts_of(StationSources sources,
                                    const view::StationRef& ref);

/// The same, from catalogs and project layers alone.
[[nodiscard]] inline StationFacts facts_of(
    const StationLayers& catalogs, const ProjectLayerListModel& projects,
    const view::StationRef& ref) {
  return facts_of(StationSources{.catalogs = catalogs, .projects = projects},
                  ref);
}

/// The labels of all of `ref`'s station types, in its provider's order: "Water
/// level, Meteorological". Empty for a station its catalog does not hold, and
/// for a project station, which has none.
[[nodiscard]] QString types_text(StationSources sources,
                                 const view::StationRef& ref);

}  // namespace mov::app
