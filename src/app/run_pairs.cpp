// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_pairs.hpp"

#include <QObject>
#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/time.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

RunPairs::RunPairs(const ProjectLayerListModel& layers,
                   const StationLayers& networks, QObject* parent)
    : QObject{parent}, layers_{&layers}, networks_{&networks} {
  follow_layers();
  follow_networks();
  QObject::connect(layers_, &ProjectLayerListModel::layersChanged, this,
                   &RunPairs::follow_layers);
  QObject::connect(layers_, &ProjectLayerListModel::settingsChanged, this,
                   &RunPairs::follow_layers);
  QObject::connect(networks_, &StationLayers::gaugesChanged, this,
                   &RunPairs::follow_networks);
}

RunPairs::~RunPairs() = default;

void RunPairs::follow_layers() {
  view::PairingInputs next = inputs_;
  next.layers = core::filter_map(layers_->layers(), pairing_layer);
  set(std::move(next));
}

void RunPairs::follow_networks() {
  view::PairingInputs next = inputs_;
  next.gauges = networks_->gauges();
  set(std::move(next));
}

PairChoices RunPairs::choices() const {
  return {.tolerance = inputs_.tolerance,
          .manual = inputs_.manual,
          .against_tide = inputs_.against_tide};
}

void RunPairs::replace_choices(PairChoices choices) {
  view::PairingInputs next = inputs_;
  next.tolerance = choices.tolerance;
  next.manual = std::move(choices.manual);
  next.against_tide = std::move(choices.against_tide);
  next.without.clear();
  set(std::move(next));
}

void RunPairs::compare_with(view::LayerId run, Against against) {
  view::PairingInputs next = inputs_;
  if (against == Against::predicted_tide) {
    next.against_tide.insert(run);
  } else {
    next.against_tide.erase(run);
  }
  set(std::move(next));
}

void RunPairs::pair_with(const view::ProjectStationRef& run,
                         std::optional<view::StationRef> station) {
  view::PairingInputs next = inputs_;
  next.manual.insert_or_assign(run, std::move(station));
  set(std::move(next));
}

void RunPairs::pair_by_rule(const view::ProjectStationRef& run) {
  view::PairingInputs next = inputs_;
  next.manual.erase(run);
  set(std::move(next));
}

void RunPairs::set_tolerance(view::PairingTolerance tolerance) {
  view::PairingInputs next = inputs_;
  next.tolerance = tolerance.length();
  set(std::move(next));
}

void RunPairs::set_default_tolerance(view::PairingTolerance tolerance) {
  if (std::exchange(default_tolerance_, tolerance.length()) ==
      inputs_.tolerance) {
    set_tolerance(tolerance);
  }
}

void RunPairs::note_without(const HasNone& answered) {
  view::PairingInputs next = inputs_;
  std::vector<core::TimeRange>& times = next.without[answered.series];
  if (not std::ranges::contains(times, answered.range)) {
    times.push_back(answered.range);
  }
  set(std::move(next));
}

void RunPairs::forget_without() {
  view::PairingInputs next = inputs_;
  next.without.clear();
  set(std::move(next));
}

void RunPairs::set(view::PairingInputs next) {
  if (next == inputs_) {
    return;
  }
  inputs_ = std::move(next);
  Q_EMIT changed();
}

}  // namespace mov::app
