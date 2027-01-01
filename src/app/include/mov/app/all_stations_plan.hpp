// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/pair_question.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"

/// All stations of a run that have a gauge, and what to ask for to compare
/// them: pairs, times and questions are those of Details (view/pairing.hpp), so
/// that the numbers are too. Pure functions.
namespace mov::app {

/// What of each station's time is compared, both ends included; nullopt: from
/// its first time, to its last.
struct TimeToCompare {
  std::optional<core::Time> from{};
  std::optional<core::Time> to{};
  friend bool operator==(const TimeToCompare&, const TimeToCompare&) = default;
};

/// Those of the times of `covers` that are compared; nullopt without one.
[[nodiscard]] std::optional<core::TimeRange> time_compared(
    const TimeToCompare& time, const core::TimeRange& covers);

/// What a plan is made of.
struct AllStationsAsked {
  view::PairingInputs inputs;
  view::LayerId run;
  TimeToCompare time{};
  /// view::observed_choice's.
  std::optional<core::coops::Datum> picked{};
  /// For the requests, which for some networks depend on the day.
  core::Time now;
};

/// A station of the run and its gauge.
struct StationPair {
  view::ProjectStationRef run;
  view::Paired gauge;
  /// The time that the station covers.
  core::TimeRange covers;
  friend bool operator==(const StationPair&, const StationPair&) = default;
};

/// The gauge is of a file: its data are here.
struct InFile {
  friend constexpr bool operator==(InFile, InFile) = default;
};
/// The gauge has nothing of the station's whole time: it said so, and so did
/// every other one near.
struct KnownToHaveNone {
  friend constexpr bool operator==(KnownToHaveNone, KnownToHaveNone) = default;
};
/// The network does not offer what is compared at this gauge for the station's
/// whole time, as its list of stations has it: nothing is asked.
struct NotThatTime {
  friend constexpr bool operator==(NotThatTime, NotThatTime) = default;
};
/// The station has nothing in the time to compare.
struct NothingModeled {
  friend constexpr bool operator==(NothingModeled, NothingModeled) = default;
};
/// How to get a gauge's data, or why there are none to get.
using GaugeData = std::variant<InFile, PairQuestion, KnownToHaveNone,
                               NotThatTime, NothingModeled>;

/// One gauge, and the stations that are compared with it over one time.
struct GaugeTask {
  view::StationRef gauge;
  /// The time that each of the stations covers.
  core::TimeRange covers;
  GaugeData data;
  /// The time compared; what the stations cover where that is NothingModeled.
  core::TimeRange within;
  /// Places in AllStationsPlan::pairs. None where its stations went to other
  /// gauges.
  std::vector<std::size_t> pairs;
  /// The requests that the data take; 0 for those that are here.
  std::size_t requests;
  friend bool operator==(const GaugeTask&, const GaugeTask&) = default;
};

struct AllStationsPlan {
  /// What is compared, and above which datum the run has it.
  core::QuantityId quantity;
  /// "Water level".
  std::string title;
  std::optional<core::VerticalDatum> datum;
  view::ComparedWith against;
  /// All of the run, with a gauge or without.
  std::size_t stations;
  /// In the run's order.
  std::vector<StationPair> pairs;
  std::vector<GaugeTask> tasks;
  /// From the first time of a pair's station to the last of any; nullopt
  /// without pairs.
  std::optional<core::TimeRange> covers;
  /// More stations can have a gauge, or another one, once a network's list is
  /// here.
  bool lists_awaited;
  /// The layers whose values are compared, as the user has them.
  std::vector<std::pair<view::LayerId, view::AdjustedTable>> layers;
};

/// nullopt where there is no such run, or it has nothing to compare. O(n log n)
/// in its stations: for the pool.
[[nodiscard]] std::optional<AllStationsPlan> all_stations_plan(
    const AllStationsAsked& asked);

/// Whether the two compare the same values of the same stations, over whatever
/// time.
[[nodiscard]] bool same_pairs(const AllStationsPlan& a,
                              const AllStationsPlan& b);

/// `plan` over the time of `asked`, which differs from what `plan` was made of
/// in that and in `now` only: the pairs are the same.
[[nodiscard]] AllStationsPlan over_another_time(AllStationsPlan plan,
                                                const AllStationsAsked& asked);

/// Which gauge the stations of a run are compared with for one quantity: as
/// view::pairing_of has it, but a station whose near gauges all turned out to
/// have no data keeps the nearest, as Details names it.
class StationPairs {
 public:
  /// `inputs` must outlive the object.
  StationPairs(const view::PairingInputs& inputs, core::QuantityId quantity);

  /// nullopt for a station without a gauge.
  [[nodiscard]] std::optional<StationPair> of(
      const view::ProjectStationRef& run) const;

 private:
  const view::PairingInputs* inputs_;
  core::QuantityId quantity_;
  /// The same before any gauge was asked; nullopt where that is no other.
  std::optional<view::PairingInputs> before_;
};

/// Adds the pair at `place` of `plan` to the task of its gauge, a new one if
/// there is none, and gives that task's place in AllStationsPlan::tasks.
[[nodiscard]] std::size_t add_to_task(AllStationsPlan& plan,
                                      const AllStationsAsked& asked,
                                      std::size_t place);

}  // namespace mov::app
