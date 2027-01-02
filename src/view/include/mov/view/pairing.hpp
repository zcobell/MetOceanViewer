// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/point_index.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

/// Which gauge stands beside a run's station, and which runs beside a gauge
/// (docs/phase6-design.md section 3.4). Pure functions of PairingInputs: when
/// those are equal, so is every pair.
///
/// The partner of a run's station for a quantity is the first that exists of
/// 1. what the user chose: "None", or a station that has the quantity;
/// 2. the nearest station of a layer of observations that has a value of the
///    quantity at the time that the run's station covers;
/// 3. the nearest gauge whose catalog entry says that it has it, and has it at
///    that time, where the entry gives times;
/// 4. the nearest gauge that may have it.
/// A run whose water level the user compares with the predicted tide has gauges
/// that predict it as partners, whether they measure or not, and no others
/// (decision 160).
///
/// 2 to 4 are within the tolerance, which is inclusive. So by meters alone
/// NDBC's record of a CO-OPS gauge cannot win and then have no water level.
///
/// In 3 and 4 a gauge that has a height on the run's datum goes before a nearer
/// one that has not (decision 157): without a common datum there are no
/// statistics. A run whose datum is not stated, or is its station's own zero,
/// takes the nearest.
///
/// Of equally near ones that of the layer that was added first wins, and of the
/// network that comes first in PairingInputs::network_order; within either the
/// first station. The order of PairingInputs::layers decides no pair.
namespace mov::view {

/// How far a gauge may stand from a run's station.
inline constexpr core::Length default_pairing_tolerance =
    PairingTolerance::standard().length();

// ---- What pairing depends on ------------------------------------------------

/// The gauges of P's catalog, to be found by where they are. O(n log n) to
/// make: for the pool, with the network's layer. A value that does not change;
/// a copy shares it.
template <io::CatalogProvider P>
class SharedGauges {
 public:
  /// Precondition: `catalog` is not null.
  explicit SharedGauges(std::shared_ptr<const io::Catalog<P>> catalog)
      : made_{make(std::move(catalog))} {}

  [[nodiscard]] const io::Catalog<P>& catalog() const& noexcept {
    return *made_->catalog;
  }
  [[nodiscard]] const io::Catalog<P>& catalog() const&& = delete;
  /// Of every entry, by its place in the catalog.
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return made_->index;
  }
  [[nodiscard]] const core::PointIndex& index() const&& = delete;

  /// Copies of one, not two of equal catalogs.
  friend bool operator==(const SharedGauges& a, const SharedGauges& b) {
    return a.made_.pointer() == b.made_.pointer();
  }

 private:
  struct Made {
    std::shared_ptr<const io::Catalog<P>> catalog;
    core::PointIndex index;
  };

  [[nodiscard]] static Made make(
      std::shared_ptr<const io::Catalog<P>> catalog) {
    auto index = core::PointIndex::build(core::to_vector(
        catalog->entries() |
        std::views::transform([](const io::CatalogEntry<P>& entry) {
          return entry.station.location;
        })));
    return {.catalog = std::move(catalog), .index = std::move(index)};
  }

  core::Shared<Made> made_;
};

/// The network's catalog is still to come.
struct Pending {
  friend constexpr bool operator==(Pending, Pending) = default;
};
/// It could not be read, and none is to come.
struct Unavailable {
  friend constexpr bool operator==(Unavailable, Unavailable) = default;
};
template <io::CatalogProvider P>
using NetworkGauges = std::variant<Pending, Unavailable, SharedGauges<P>>;

/// The gauges of every network, by its type; at first all are Pending.
using Gauges =
    core::apply_types<core::map_types<core::AppNetworks, NetworkGauges>,
                      std::tuple>;

/// A layer's series and where its stations are, which are the same stations.
class PlacedStations {
 public:
  /// Preconditions: `places` is not null, and was built from the locations of
  /// `stations`.
  PlacedStations(AdjustedTable stations,
                 std::shared_ptr<const ProjectPayload> places)
      : stations_{std::move(stations)}, places_{std::move(places)} {
    assert(places_ != nullptr and
           std::ranges::equal(
               places_->position_keys(),
               std::views::iota(std::size_t{0}, stations_.size()), {}, {},
               [this](std::size_t i) {
                 return position_key(stations_.location(core::StationIndex{i}));
               }));
  }

  [[nodiscard]] const AdjustedTable& stations() const& noexcept {
    return stations_;
  }
  [[nodiscard]] const AdjustedTable& stations() const&& = delete;
  [[nodiscard]] const ProjectPayload& places() const& noexcept {
    return *places_;
  }
  [[nodiscard]] const ProjectPayload& places() const&& = delete;

  friend bool operator==(const PlacedStations&,
                         const PlacedStations&) = default;

 private:
  AdjustedTable stations_;
  std::shared_ptr<const ProjectPayload> places_;
};

/// A layer of stations, as far as pairing needs it.
struct PairingLayer {
  LayerId id;
  /// A run's stations have partners, those of observations are partners.
  LayerRole role;
  /// Decides whether a run is listed beside a gauge (shown_runs_beside), and no
  /// pair: observations that are hidden on the map still pair.
  bool shown;
  PlacedStations placed;

  [[nodiscard]] const AdjustedTable& stations() const& noexcept {
    return placed.stations();
  }
  [[nodiscard]] const AdjustedTable& stations() const&& = delete;

  friend bool operator==(const PairingLayer&, const PairingLayer&) = default;
};

/// The user's partners of runs' stations, whatever the quantity; nullopt for
/// "None". One of a layer that is gone, or no run any more, has no effect.
using ManualPairs = std::map<ProjectStationRef, std::optional<StationRef>>;

/// A gauge of any network, and never a layer's station.
using GaugeRef =
    core::apply_types<core::map_types<core::AppNetworks, CatalogRef>,
                      std::variant>;

struct SeriesOfGauge {
  GaugeRef gauge;
  GaugeSeries series;
  friend auto operator<=>(const SeriesOfGauge&, const SeriesOfGauge&) = default;
};
/// What gauges had none of when they were asked, and for which times. For a
/// run's station whose time lies within one of those the gauge is no partner
/// any more, unless the user chose it; for another it is asked again. That
/// holds for a gauge whose catalog entry names the series too: CO-OPS dates
/// none.
///
/// Whoever asks adds to it when the answer is that there is no data, to
/// ObservedChoice::if_none as well, and never when a request failed.
using FoundWithout = std::map<SeriesOfGauge, std::vector<core::TimeRange>>;

/// The runs whose water level the user compares with the predicted tide, and
/// not with a measured one (decision 160). One that is gone, or is no run any
/// more, has no effect.
using RunsAgainstTide = std::set<LayerId>;

/// All that a pair depends on. Whoever keeps pairs makes these anew when
/// something may have changed, and has nothing to do where they are equal to
/// those it had. That is
/// - for ProjectLayerListModel::settingsChanged: a layer's role, and what is
///   stated or shifted;
/// - for layersChanged: a layer that came, went, was shown or hidden, and not
///   its name or color;
/// - for a catalog that is installed or cannot be read, the tolerance, the
///   user's pairs, a run that is compared with the tide or no longer, and a
///   gauge that turned out to have no such data.
///
/// What is asked of a gauge depends on more, the time and the user's datum: so
/// compare the ObservedChoice too.
struct PairingInputs {
  /// In the order of the application's list. No two have one id.
  std::vector<PairingLayer> layers{};
  Gauges gauges{};
  core::Length tolerance = default_pairing_tolerance;
  ManualPairs manual{};
  RunsAgainstTide against_tide{};
  FoundWithout without{};
  /// Each network once: which comes first of two whose gauges are equally near.
  std::array<Network, every_network.size()> network_order = display_order;
  friend bool operator==(const PairingInputs&, const PairingInputs&) = default;
};

// ---- Pairs ------------------------------------------------------------------

/// What a series of a run is compared with: the same quantity, or the tide that
/// is predicted at the gauge. It says what to ask for (observed_choice), and
/// that the comparison is "against the predicted tide".
using ComparedWith = std::variant<core::QuantityId, PredictedTide>;

/// What the series `quantity` of the layer `run` is compared with, as the user
/// has it. Only a water level is compared with the tide.
[[nodiscard]] ComparedWith compared_with(const PairingInputs& inputs,
                                         LayerId run,
                                         const core::QuantityId& quantity);

/// Which step of the rule a partner is of, in the rule's order.
enum class PairedBy : std::uint8_t {
  user,
  own_file,
  known_gauge,
  /// It may have none of the quantity: then it is FoundWithout.
  possible_gauge,
};

struct Paired {
  /// Never of a run.
  StationRef station;
  core::Length distance;
  PairedBy by;
  ComparedWith against;
  /// The run's datum, where it is why a nearer gauge of the same step is not
  /// the partner: "nearest with NAVD88".
  std::optional<RunDatum> nearest_with{};
  friend bool operator==(const Paired&, const Paired&) = default;
};
/// Nothing within the tolerance has the quantity at the run's time:
/// nearest_beyond names the next.
struct NoneNear {
  friend constexpr bool operator==(NoneNear, NoneNear) = default;
};
/// A catalog that is still to come can have a partner that goes before what is
/// known so far, or the one that the user chose. So nothing is asked for yet.
struct Undecided {
  friend constexpr bool operator==(Undecided, Undecided) = default;
};
/// Why the station that the user chose is no partner.
enum class WhyGone : std::uint8_t {
  layer_removed,
  used_as_run,     ///< its layer is a run's now
  no_catalog,      ///< its network's could not be read
  not_in_catalog,  ///< the installed one does not list it
};
struct PairGone {
  StationRef chosen;
  WhyGone why;
  friend bool operator==(const PairGone&, const PairGone&) = default;
};
/// The user chose "None".
struct UnpairedByUser {
  friend constexpr bool operator==(UnpairedByUser, UnpairedByUser) = default;
};
using Pairing =
    std::variant<Paired, NoneNear, Undecided, PairGone, UnpairedByUser>;

/// The pair of a run's station for `quantity`; nullopt when `run` is no run's
/// station, or the run has no such series, or that series does not say what it
/// measures (the generic `value`). A partner that the user chose and that does
/// not have the quantity leaves it to the rule: a gage height site says nothing
/// of the wind. One that has it, at other times, stays the user's.
[[nodiscard]] std::optional<Pairing> pairing_of(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity);

/// pairing_of as it would be, had the user chosen nothing for this station.
[[nodiscard]] std::optional<Pairing> pairing_by_rule(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity);

/// A station that has the quantity, for the user to choose.
struct Nearby {
  StationRef station;
  core::Length distance;
  /// By which step it can be the partner, never by `user`; or the days that it
  /// covers, where it has nothing of the quantity at the run's time: then it is
  /// none by the rule. Days of the run can be among those of a file's station,
  /// which measured nothing on them.
  std::variant<PairedBy, NotThen> as;
  /// The run's datum, where a gauge has the quantity on it at that time. Not
  /// told of a station of a file.
  std::optional<RunDatum> on{};
  friend bool operator==(const Nearby&, const Nearby&) = default;
};

/// Every station within the tolerance of a run's that has `quantity`, in the
/// rule's order and then those that have it at other times. So the first is the
/// partner while the user chooses none and no catalog is Pending. Empty where
/// pairing_of is nullopt.
[[nodiscard]] std::vector<Nearby> within_reach(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity);

/// Where pairing_of gives NoneNear, what to name instead: the first of
/// within_reach if the tolerance reached one tolerance past the nearest station
/// that has `quantity`. That can be one near by that has it at other times.
/// nullopt when there is none on earth. For the station that is shown; a table
/// of a whole run does without.
[[nodiscard]] std::optional<Nearby> nearest_beyond(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity);

// ---- The same from the gauge's side -----------------------------------------

/// A station of a run that has the gauge as its partner.
struct RunStation {
  ProjectStationRef station;
  core::Length distance;
  PairedBy by;
  friend bool operator==(const RunStation&, const RunStation&) = default;
};
/// The stations of one run that have the gauge as their partner: one at least,
/// first those that the user paired, then the nearer; of equally near ones the
/// first of the run.
struct RunBeside {
  LayerId layer;
  ComparedWith against;
  std::vector<RunStation> stations;
  friend bool operator==(const RunBeside&, const RunBeside&) = default;
};

/// The shown runs that have `observed`, a gauge or a station of a layer of
/// observations, as their partner for `quantity`, in the layers' order: the
/// inverse of pairing_of. Of a water level some can be compared with what the
/// gauge measured and others with its tide. Empty for a run's station.
[[nodiscard]] std::vector<RunBeside> shown_runs_beside(
    const PairingInputs& inputs, const StationRef& observed,
    const core::QuantityId& quantity);

/// `inputs` with `run` as the only run that is shown, whether it is or not: for
/// what is beside a gauge while one run is what the user looks at.
[[nodiscard]] PairingInputs led_by(PairingInputs inputs, LayerId run);

/// What shown_runs_beside has of led_by(inputs, run).
/// NoneNear where none of its stations has `observed` as its partner for
/// `quantity`, or there is no such run; Undecided while one of them can still
/// turn out to.
using BesideInRun = std::variant<RunBeside, NoneNear, Undecided>;
[[nodiscard]] BesideInRun run_beside(const PairingInputs& inputs, LayerId run,
                                     const StationRef& observed,
                                     const core::QuantityId& quantity);

/// The station that is drawn for a run: `selected` when it is among them, else
/// the first.
[[nodiscard]] const RunStation& drawn_station(
    const RunBeside& run,
    const std::optional<ProjectStationRef>& selected) noexcept;
const RunStation& drawn_station(
    RunBeside&&, const std::optional<ProjectStationRef>&) = delete;

// ---- What is compared, and what is asked of the gauge -----------------------

/// The quantities of a run that can be compared, those first that a network
/// observes, else in the order of its series; the components of a computed
/// speed come last, as people read a wind or a current by its speed. So a run
/// of components starts at the speed, which its display starts with. Neither a
/// direction (core::ComparisonErrc) nor a series that does not say what it
/// measures is among them.
[[nodiscard]] std::vector<core::QuantityId> compared_quantities(
    const AdjustedTable& run);

/// The quantities for which a shown run has `observed` as its partner, by the
/// runs' order and compared_quantities, each once.
[[nodiscard]] std::vector<core::QuantityId> quantities_beside(
    const PairingInputs& inputs, const StationRef& observed);

/// The time that a run's station covers, moved as its layer is: what the gauge
/// is asked for when that station is selected. nullopt without a time, and for
/// a station that is not there.
[[nodiscard]] std::optional<core::TimeRange> run_times(
    const PairingInputs& inputs, const ProjectStationRef& run);

/// What to ask of `partner` for what a run is compared with, which is
/// Paired::against or RunBeside::against, from a run's station and from the
/// gauge itself alike. `range` is the time that will be asked for: the
/// run_times of the selected station, or what the user chose at the gauge.
/// `picked` is the datum that the user picked last at a CO-OPS station
/// (decision 153).
///
/// A water level is asked for on `picked`, else on the datum of the first shown
/// run beside the gauge, in the layers' order, that the gauge has then
/// (decision 133), else on the gauge's default; the choice says whose datum it
/// is (DatumBy). A run without a datum, or on one that means something at its
/// own station only (STND, CD), leaves it to the next. The measured level and
/// the tide are asked for on one datum: it is that of all runs beside the
/// gauge, whichever they are compared with.
///
/// Of a station of observations it is its ProjectStation, which asks nothing.
/// nullopt when `partner` does not have it, or is gone.
[[nodiscard]] std::optional<ObservedChoice> observed_choice(
    const PairingInputs& inputs, const StationRef& partner,
    const ComparedWith& what, const core::TimeRange& range,
    const std::optional<core::coops::Datum>& picked);

/// No run beside a gauge leads it to a datum.
struct NoDatumBeside {
  friend constexpr bool operator==(NoDatumBeside, NoDatumBeside) = default;
};
/// The datum of the first run beside a gauge whose datum the gauge has.
/// Undecided where none is known, but a run's station near the gauge has no
/// pair yet and can turn out to have this one.
using DatumBeside = std::variant<NoDatumBeside, Undecided, core::coops::Datum>;

/// The datum in `range` on which a CO-OPS station that is selected starts, with
/// its own default product. NoDatumBeside for any other station.
[[nodiscard]] DatumBeside datum_beside(const PairingInputs& inputs,
                                       const StationRef& gauge,
                                       const core::TimeRange& range);

}  // namespace mov::view
