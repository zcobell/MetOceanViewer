// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"

namespace mov::app {

/// Which gauge belongs to which station of a run: the one owner of
/// view::PairingInputs, which its functions answer from. It follows the layers
/// and the networks' catalogs, and keeps what the user chose and what gauges
/// turned out not to have.
///
/// Make it before whoever reads inputs() when a layer or a catalog changes: the
/// slots of one signal run in the order they were connected. GUI thread.
class RunPairs : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object.
  RunPairs(const ProjectLayerListModel& layers, const StationLayers& networks,
           QObject* parent = nullptr);
  RunPairs(const RunPairs&) = delete;
  RunPairs& operator=(const RunPairs&) = delete;
  RunPairs(RunPairs&&) = delete;
  RunPairs& operator=(RunPairs&&) = delete;
  ~RunPairs() override;

  [[nodiscard]] const view::PairingInputs& inputs() const noexcept {
    return inputs_;
  }

  /// Compares the water level of the run `run` with its gauges' predicted tide,
  /// or with what they measured.
  void compare_with_tide(view::LayerId run, bool tide);
  /// The gauge answered that it has none of the series at the time `then`:
  /// another one is the partner then.
  void found_without(const view::SeriesOfGauge& series,
                     const core::TimeRange& then);
  /// Forgets what gauges were found without, so that they are asked again.
  void forget_without();

 Q_SIGNALS:
  /// inputs() are others, and with them perhaps some pair.
  void changed();

 private:
  void follow_layers();
  void follow_networks();
  /// `next` for the inputs now; told of when it differs.
  void set(view::PairingInputs next);

  const ProjectLayerListModel* layers_;
  const StationLayers* networks_;
  view::PairingInputs inputs_;
};

}  // namespace mov::app
