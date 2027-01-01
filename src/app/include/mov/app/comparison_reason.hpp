// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>
#include <variant>

#include "mov/app/comparison_words.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"

/// Why a run is not compared with a gauge, and what the user can do about it.
namespace mov::app {

/// Pairs the shown run's station with `station`.
struct PairNearest {
  view::StationRef station;
};
/// Opens the dialog that states what a layer's file leaves out.
struct StateUnits {
  view::LayerId layer;
};
/// Opens the dialog that shifts a layer.
struct ShiftRun {
  view::LayerId layer;
};
struct ShowOnDatum {
  core::coops::Datum datum;
};
struct ShowCompared {
  view::ComparedWith what;
};
struct ShowTime {
  core::TimeRange time;
};
/// Asks the gauge's network again.
struct TryAgain {};
/// Asks it for the first time, for data that were held back.
struct LoadGauge {};
/// What the button beside a reason does; monostate: there is none.
using WayOut =
    std::variant<std::monostate, PairNearest, StateUnits, ShiftRun, ShowOnDatum,
                 ShowCompared, ShowTime, TryAgain, LoadGauge>;

struct Reason {
  QString text;
  WayOut way_out{};
};

/// What the button says; empty for none.
[[nodiscard]] QString button_text(const WayOut& way, StationSources stations);

/// Why the run's station `run`, compared for `quantity`, stands without its
/// gauge (ModelComparison::gauge); empty where the gauge is there, or its line
/// is being made, which is too short to tell. Where none is near it names the
/// nearest.
[[nodiscard]] Reason reason_without_gauge(const GaugeStatus& status,
                                          const view::ProjectStationRef& run,
                                          const core::QuantityId& quantity,
                                          const view::PairingInputs& inputs,
                                          StationSources stations);

/// The network's station `gauge` is shown with something that no run beside it
/// has, and one has another quantity; nullopt where none has.
[[nodiscard]] std::optional<Reason> other_quantity(
    const view::PairingInputs& inputs, const view::StationRef& gauge,
    const QString& shown);

/// A run and the gauge that it stands beside.
struct RunAtGauge {
  view::ProjectStationRef run;
  view::StationRef gauge;
  view::ComparedWith against;
  /// The gauge is the station that is shown, so its time can be another.
  bool gauge_is_shown;
  /// The time compared.
  core::TimeRange within;
};
/// Why it has no measures: `why`, of the two that `who` names.
[[nodiscard]] Reason reason_of(const view::NotCompared& why,
                               const RunAtGauge& at,
                               const comparison_words::Who& who,
                               const view::PairingInputs& inputs,
                               const comparison_words::Times& times);

}  // namespace mov::app
