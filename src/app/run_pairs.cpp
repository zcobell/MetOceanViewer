// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_pairs.hpp"

#include <QObject>
#include <algorithm>
#include <utility>
#include <vector>

#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/time.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"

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

void RunPairs::compare_with_tide(view::LayerId run, bool tide) {
  view::PairingInputs next = inputs_;
  if (tide) {
    next.against_tide.insert(run);
  } else {
    next.against_tide.erase(run);
  }
  set(std::move(next));
}

void RunPairs::found_without(const view::SeriesOfGauge& series,
                             const core::TimeRange& then) {
  view::PairingInputs next = inputs_;
  std::vector<core::TimeRange>& times = next.without[series];
  if (not std::ranges::contains(times, then)) {
    times.push_back(then);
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
