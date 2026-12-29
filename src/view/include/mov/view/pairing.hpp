// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

/// Which gauge stands beside a run's station, and which runs beside a gauge
/// (docs/phase6-design.md section 3.4). Pure functions of PairingInputs: when
/// those are equal, so is every pair.
///
/// The partner of a run's station for a quantity is the first that exists of
/// 1. what the user chose, a station or "None";
/// 2. the nearest station of a layer of observations that has the quantity;
/// 3. the nearest gauge whose catalog entry says that it offers it;
/// 4. the nearest gauge that may offer it.
/// 2 to 4 are within the tolerance, which is inclusive. So by meters alone
/// NDBC's record of a CO-OPS gauge cannot win and then have no water level.
///
/// Of equally near ones that of the layer that was added first wins, and of the
/// network that is listed first (display_order); within either the first
/// station. The order of PairingInputs::layers decides no pair.
namespace mov::view {

/// How far a gauge may stand from a run's station (decision 71).
inline constexpr core::Length default_pairing_tolerance =
    core::Length::in(100.0, core::LengthUnit::meter);

// ---- What pairing depends on ------------------------------------------------

/// The gauges of P's catalog, to be found by where they are. O(n log n) to
/// build: for the pool, with the network's layer.
template <io::CatalogProvider P>
class NetworkGauges {
 public:
  /// Precondition: `catalog` is not null.
  explicit NetworkGauges(std::shared_ptr<const io::Catalog<P>> catalog)
      : catalog_{std::move(catalog)},
        index_{core::PointIndex::build(core::to_vector(
            catalog_->entries() |
            std::views::transform([](const io::CatalogEntry<P>& entry) {
              return entry.station.location;
            })))} {}

  [[nodiscard]] const io::Catalog<P>& catalog() const& noexcept {
    return *catalog_;
  }
  [[nodiscard]] const io::Catalog<P>& catalog() const&& = delete;
  /// Of every entry, by its place in the catalog.
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  [[nodiscard]] const core::PointIndex& index() const&& = delete;

 private:
  std::shared_ptr<const io::Catalog<P>> catalog_;
  core::PointIndex index_;
};

/// Null while no catalog of the network is installed.
template <io::CatalogProvider P>
using SharedGauges = std::shared_ptr<const NetworkGauges<P>>;

/// The gauges of every network, by its type.
using Gauges =
    core::apply_types<core::map_types<io::CatalogProviders, SharedGauges>,
                      std::tuple>;

/// A layer of stations, as far as pairing needs it.
struct PairingLayer {
  LayerId id;
  /// A run's stations have partners, those of observations are partners.
  LayerRole role;
  /// Decides whether a run is listed beside a gauge (runs_beside), and no pair:
  /// observations that are hidden on the map still pair.
  bool shown;
  AdjustedTable stations;
  /// Where the stations are; never null, and built from those of `stations`.
  std::shared_ptr<const ProjectPayload> places;
  friend bool operator==(const PairingLayer&, const PairingLayer&) = default;
};

/// The user's partners of runs' stations, whatever the quantity; nullopt for
/// "None". One of a layer that is gone, or no run any more, has no effect.
using ManualPairs = std::map<ProjectStationRef, std::optional<StationRef>>;

/// A gauge that may offer a quantity and, once asked, had none. It is no
/// partner for it any more, unless the user chose it.
struct FoundWithout {
  StationRef gauge;
  core::Quantity quantity;
  friend auto operator<=>(const FoundWithout&, const FoundWithout&) = default;
};

/// All that a pair, and what is asked of its gauge, depends on. Whoever keeps
/// pairs makes these anew when something may have changed, and has nothing to
/// do where they are equal to those it had. That is
/// - for ProjectLayerListModel::settingsChanged: a layer's role, which is in no
///   display's identity (app::ProjectSeries), and what is stated or shifted;
/// - for layersChanged: a layer that came, went, was shown or hidden, and not
///   its name or color;
/// - for a catalog that is installed, the tolerance, the user's pairs, and a
///   gauge that turned out to have no such data.
///
/// Until every network has a catalog, or cannot get one, another gauge can
/// still win: who fetches for a pair waits for that.
struct PairingInputs {
  /// In the order of the application's list. No two have one id.
  std::vector<PairingLayer> layers{};
  Gauges gauges{};
  core::Length tolerance = default_pairing_tolerance;
  ManualPairs manual{};
  std::set<FoundWithout> without{};
  friend bool operator==(const PairingInputs&, const PairingInputs&) = default;
};

// ---- Pairs ------------------------------------------------------------------

/// Which step of the rule a partner is of, in the rule's order.
enum class PairedBy : std::uint8_t {
  user,
  own_file,
  known_gauge,
  /// It may have none of the quantity: then it is a FoundWithout.
  possible_gauge,
};

struct Paired {
  /// Never of a run.
  StationRef station;
  core::Length distance;
  PairedBy by;
  friend bool operator==(const Paired&, const Paired&) = default;
};
/// Nothing within the tolerance offers the quantity.
struct NoneNear {
  /// What the rule gives when the tolerance reaches past the nearest one that
  /// does; nullopt when there is none on earth.
  std::optional<Paired> nearest;
  friend bool operator==(const NoneNear&, const NoneNear&) = default;
};
/// Why the station that the user chose is no partner.
enum class WhyGone : std::uint8_t {
  layer_removed,
  used_as_run,     ///< its layer is a run's now
  no_catalog,      ///< its network has none installed (yet)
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
using Pairing = std::variant<Paired, NoneNear, PairGone, UnpairedByUser>;

/// The pair of a run's station for `quantity`; nullopt when `run` is no run's
/// station, or the run has no such series, or that series does not say what it
/// measures (the generic `value`).
[[nodiscard]] std::optional<Pairing> pairing_of(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity);

/// Every station within the tolerance of a run's that offers `quantity`, in the
/// rule's order, so the first is the partner while the user chooses none.
/// Empty where pairing_of is nullopt.
[[nodiscard]] std::vector<Paired> within_reach(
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
/// first those that the user paired, then the nearer.
struct RunBeside {
  LayerId layer;
  std::vector<RunStation> stations;
  friend bool operator==(const RunBeside&, const RunBeside&) = default;
};

/// The shown runs that have `observed`, a gauge or a station of a layer of
/// observations, as their partner for `quantity`, in the layers' order: the
/// inverse of pairing_of. Empty for a run's station.
[[nodiscard]] std::vector<RunBeside> runs_beside(
    const PairingInputs& inputs, const StationRef& observed,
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
/// observes, else in the order of its series. So a run of wind components
/// starts at the wind speed. Neither a direction (core::ComparisonErrc) nor a
/// series that does not say what it measures is among them.
[[nodiscard]] std::vector<core::QuantityId> compared_quantities(
    const AdjustedTable& run);

/// The quantities for which a shown run has `observed` as its partner, by the
/// runs' order and compared_quantities, each once.
[[nodiscard]] std::vector<core::QuantityId> quantities_beside(
    const PairingInputs& inputs, const StationRef& observed);

/// The datum of WantedDatum::run: of `runs` (runs_beside of the gauge), the
/// first that is on a datum with a meaning beyond its own station. A run whose
/// datum is not stated leaves it to the next.
[[nodiscard]] std::optional<core::VerticalDatum> datum_to_follow(
    const PairingInputs& inputs, std::span<const RunBeside> runs,
    const core::QuantityId& quantity);

/// What to ask of `partner` for `quantity` (observed_choice, by its entry); of
/// a station of observations its ProjectStation, which asks nothing. nullopt
/// when it does not offer the quantity, or is gone.
[[nodiscard]] std::optional<MemberChoice> observed_choice(
    const PairingInputs& inputs, const StationRef& partner,
    const core::QuantityId& quantity, const WantedDatum& wanted);

/// The time that a run's station covers, moved as its layer is: what the gauge
/// is asked for when that station is selected. nullopt without a time, and for
/// a station that is not there.
[[nodiscard]] std::optional<core::TimeRange> run_times(
    const PairingInputs& inputs, const ProjectStationRef& run);

}  // namespace mov::view
