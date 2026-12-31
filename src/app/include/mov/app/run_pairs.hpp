// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstdint>
#include <optional>

#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// What the water level of a run is compared with.
enum class Against : std::uint8_t { measured, predicted_tide };

/// A gauge has none of a series at a time: it answered so.
struct HasNone {
  view::SeriesOfGauge series;
  core::TimeRange range;
  friend bool operator==(const HasNone&, const HasNone&) = default;
};

/// What the user has a say in, of all that a pair depends on.
struct PairChoices {
  core::Length tolerance = view::default_pairing_tolerance;
  view::ManualPairs manual{};
  view::RunsAgainstTide against_tide{};
  friend bool operator==(const PairChoices&, const PairChoices&) = default;
};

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

  /// All that the user chose, for a session to keep.
  [[nodiscard]] PairChoices choices() const;
  /// Puts `choices` in place of all of the user's, as a session has them, and
  /// forgets what gauges were found without. changed() comes once at most.
  void replace_choices(PairChoices choices);

  /// Compares the water level of the run `run` with this of its gauges.
  void compare_with(view::LayerId run, Against against);
  /// The partner of `run` is `station`, wherever it is; none for nullopt.
  void pair_with(const view::ProjectStationRef& run,
                 std::optional<view::StationRef> station);
  /// Its partner is what is near again.
  void pair_by_rule(const view::ProjectStationRef& run);
  /// How far a gauge can be from a run's station.
  void set_tolerance(view::PairingTolerance tolerance);
  /// The one that a new session starts with. That of this session goes with it
  /// while it is the one before: the user has not said otherwise here.
  void set_default_tolerance(view::PairingTolerance tolerance);
  /// Another gauge is the partner then.
  void note_without(const HasNone& answered);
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
  core::Length default_tolerance_ = view::default_pairing_tolerance;
};

}  // namespace mov::app
