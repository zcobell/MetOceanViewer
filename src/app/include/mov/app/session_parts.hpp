// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

namespace mov::app {

class AddData;
class Compare;
class Details;
class MapCamera;
class ModelComparison;
class ProjectLayerListModel;
class Query;
class RunPairs;
class SavedAnswers;
class Selection;
class StationLayers;

/// The view-models that a session is taken from (capture_session) and put into
/// (install_session). Each must outlive whoever holds this.
struct SessionParts {
  AddData& files;
  ProjectLayerListModel& layers;
  StationLayers& networks;
  SavedAnswers& answers;
  MapCamera& camera;
  Selection& selection;
  RunPairs& pairs;
  Query& query;
  const ModelComparison& comparison;
  Details& details;
  Compare& compare;
};

}  // namespace mov::app
