// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/pairing.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <limits>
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
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/nearest_on_ground.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/quantity.hpp"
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
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::view {

namespace {

/// Whether `quantity` says what a series measures: two series that are only
/// `value` need not measure the same.
[[nodiscard]] bool says_what(const core::QuantityId& quantity) {
  return quantity != core::QuantityId{core::GenericQuantity::value()};
}

[[nodiscard]] const PairingLayer* layer_of(const PairingInputs& inputs,
                                           LayerId id) {
  const auto found = std::ranges::find(inputs.layers, id, &PairingLayer::id);
  return found != inputs.layers.end() ? &*found : nullptr;
}

/// The entry of a network's gauge, or why there is none.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<const io::CatalogEntry<P>*, WhyGone> entry_of(
    const Gauges& gauges, const CatalogRef<P>& ref) {
  const SharedGauges<P>& network = std::get<SharedGauges<P>>(gauges);
  if (network == nullptr) {
    return std::unexpected{WhyGone::no_catalog};
  }
  const io::CatalogEntry<P>* const entry = network->catalog().find(ref.id);
  if (entry == nullptr) {
    return std::unexpected{WhyGone::not_in_catalog};
  }
  return entry;
}

/// Where a station is that can be a partner, or why it cannot.
[[nodiscard]] std::expected<core::Location, WhyGone> partner_at(
    const PairingInputs& inputs, const StationRef& partner) {
  using Out = std::expected<core::Location, WhyGone>;
  return std::visit(
      core::Overloaded{
          [&](const ProjectStationRef& ref) -> Out {
            const PairingLayer* const layer = layer_of(inputs, ref.layer);
            if (layer == nullptr or ref.station >= layer->stations.size()) {
              return std::unexpected{WhyGone::layer_removed};
            }
            if (layer->role == LayerRole::model) {
              return std::unexpected{WhyGone::used_as_run};
            }
            return layer->stations.location(core::StationIndex{ref.station});
          },
          [&]<io::CatalogProvider P>(const CatalogRef<P>& ref) -> Out {
            return entry_of(inputs.gauges, ref)
                .transform([](const io::CatalogEntry<P>* entry) {
                  return entry->station.location;
                });
          }},
      partner);
}

// ---- Where partners are looked for ----

// A source of partners for one quantity: its stations' index, where station i
// is, by which step it can be one (nullopt: it does not offer the quantity),
// its name, and its rank among sources whose stations are equally near.

/// A layer of observations with a series of the quantity.
struct LayerSource {
  const PairingLayer* layer;
  const AdjustedSeries* series;

  static constexpr std::array possible_steps{PairedBy::own_file};

  [[nodiscard]] const core::PointIndex& index() const {
    return layer->places->index();
  }
  [[nodiscard]] core::Location at(std::uint32_t i) const {
    return layer->stations.location(core::StationIndex{i});
  }
  [[nodiscard]] std::optional<PairedBy> step_of(std::uint32_t i) const {
    return layer->stations.has_value(core::StationIndex{i}, *series)
               ? std::optional{PairedBy::own_file}
               : std::nullopt;
  }
  [[nodiscard]] StationRef ref(std::uint32_t i) const {
    return ProjectStationRef{.layer = layer->id, .station = i};
  }
  /// Layers are told apart by their ids, which are in the ref.
  [[nodiscard]] static std::size_t rank() noexcept { return 0; }
};

/// A network that has the quantity.
template <io::CatalogProvider P>
struct NetworkSource {
  const NetworkGauges<P>* gauges;
  core::Quantity quantity;
  const std::set<FoundWithout>* without;

  static constexpr std::array possible_steps{PairedBy::known_gauge,
                                             PairedBy::possible_gauge};

  [[nodiscard]] const core::PointIndex& index() const {
    return gauges->index();
  }
  [[nodiscard]] const io::CatalogEntry<P>& entry(std::uint32_t i) const {
    return gauges->catalog().entries()[i];
  }
  [[nodiscard]] core::Location at(std::uint32_t i) const {
    return entry(i).station.location;
  }
  [[nodiscard]] std::optional<PairedBy> step_of(std::uint32_t i) const {
    const Offer offer = ObservedOf<P>::offer(entry(i).caps, quantity);
    if (offer == Offer::no or
        without->contains({.gauge = ref(i), .quantity = quantity})) {
      return std::nullopt;
    }
    return offer == Offer::yes ? PairedBy::known_gauge
                               : PairedBy::possible_gauge;
  }
  [[nodiscard]] StationRef ref(std::uint32_t i) const {
    return CatalogRef<P>{.id = entry(i).station.id};
  }
  [[nodiscard]] static std::size_t rank() {
    return static_cast<std::size_t>(
        std::ranges::find(display_order, network_of<P>) -
        display_order.begin());
  }
};

/// Calls `f(source)` for each layer and each network that can have a partner
/// for `quantity`.
template <class F>
void for_each_source(const PairingInputs& inputs,
                     const core::QuantityId& quantity, F f) {
  for (const PairingLayer& layer : inputs.layers) {
    const AdjustedSeries* const series = layer.role == LayerRole::observations
                                             ? layer.stations.find(quantity)
                                             : nullptr;
    if (series != nullptr) {
      f(LayerSource{.layer = &layer, .series = series});
    }
  }
  const auto* const registered = std::get_if<core::Quantity>(&quantity);
  if (registered == nullptr) {
    return;  // no network has a quantity that only a file names
  }
  for_each_catalog_provider([&]<class P>() {
    const SharedGauges<P>& gauges = std::get<SharedGauges<P>>(inputs.gauges);
    if (gauges != nullptr and ObservedOf<P>::has(*registered)) {
      f(NetworkSource<P>{.gauges = gauges.get(),
                         .quantity = *registered,
                         .without = &inputs.without});
    }
  });
}

/// A partner, and its source's rank.
struct Candidate {
  Paired pair;
  std::size_t rank;
};

/// The rule's order: the step, the distance, and what decides a tie.
[[nodiscard]] bool goes_before(const Candidate& a, const Candidate& b) {
  return std::tie(a.pair.by, a.pair.distance, a.rank, a.pair.station) <
         std::tie(b.pair.by, b.pair.distance, b.rank, b.pair.station);
}

/// The nearest of one step within `radius` of `at`.
[[nodiscard]] std::optional<Paired> nearest_of(const PairingInputs& inputs,
                                               const core::QuantityId& quantity,
                                               core::Location at,
                                               core::Length radius,
                                               PairedBy step) {
  std::vector<Candidate> found;  // one of each source
  for_each_source(inputs, quantity, [&](const auto& source) {
    if (not std::ranges::contains(source.possible_steps, step)) {
      return;
    }
    const auto nearest = core::nearest_on_ground(
        source.index(), at, radius,
        [&source](std::uint32_t i) { return source.at(i); },
        [&](std::uint32_t i) { return source.step_of(i) == step; });
    if (nearest) {
      found.push_back({.pair = {.station = source.ref(nearest->index),
                                .distance = nearest->distance,
                                .by = step},
                       .rank = source.rank()});
    }
  });
  const auto best = std::ranges::min_element(found, goes_before);
  return best != found.end() ? std::optional{best->pair} : std::nullopt;
}

/// The steps that need no choice of the user, in the rule's order.
constexpr std::array rule_steps{PairedBy::own_file, PairedBy::known_gauge,
                                PairedBy::possible_gauge};

/// The partner that the rule gives within `radius`, without the user's choice.
[[nodiscard]] std::optional<Paired> by_rule(const PairingInputs& inputs,
                                            const core::QuantityId& quantity,
                                            core::Location at,
                                            core::Length radius) {
  return core::find_map(rule_steps, [&](PairedBy step) {
    return nearest_of(inputs, quantity, at, radius, step);
  });
}

/// How far the nearest station is that offers `quantity`, looked for in ever
/// wider circles from `reach` on: a search of the whole earth asks every gauge.
[[nodiscard]] std::optional<core::Length> nearest_distance(
    const PairingInputs& inputs, const core::QuantityId& quantity,
    core::Location at, core::Length reach) {
  constexpr std::array times_wider{4.0,
                                   16.0,
                                   64.0,
                                   256.0,
                                   1024.0,
                                   4096.0,
                                   std::numeric_limits<double>::infinity()};
  return core::find_map(times_wider, [&](double wider) {
    const std::vector<Paired> found =
        core::filter_map(rule_steps, [&](PairedBy s) {
          return nearest_of(inputs, quantity, at, reach * wider, s);
        });
    const auto nearest = std::ranges::min_element(found, {}, &Paired::distance);
    return nearest != found.end() ? std::optional{nearest->distance}
                                  : std::nullopt;
  });
}

/// The pair that the user chose of the station at `at`.
[[nodiscard]] Pairing by_hand(const PairingInputs& inputs, core::Location at,
                              const std::optional<StationRef>& chosen) {
  if (not chosen) {
    return UnpairedByUser{};
  }
  const auto partner = partner_at(inputs, *chosen);
  if (not partner) {
    return PairGone{.chosen = *chosen, .why = partner.error()};
  }
  return Paired{.station = *chosen,
                .distance = core::distance(at, *partner),
                .by = PairedBy::user};
}

/// The place of `run`, when it is a run's station and the run has a series of
/// `quantity` that says what it measures.
[[nodiscard]] std::optional<core::Location> run_at(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity) {
  const PairingLayer* const layer = layer_of(inputs, run.layer);
  if (layer == nullptr or layer->role != LayerRole::model or
      run.station >= layer->stations.size() or not says_what(quantity) or
      layer->stations.find(quantity) == nullptr) {
    return std::nullopt;
  }
  return layer->stations.location(core::StationIndex{run.station});
}

/// pairing_of, where the station is at `at`; nullopt in place of NoneNear: to
/// look for the nearest beyond the tolerance takes longer, and runs_beside does
/// not ask for it.
[[nodiscard]] std::optional<Pairing> chosen_or_near(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity, core::Location at) {
  if (const auto manual = inputs.manual.find(run);
      manual != inputs.manual.end()) {
    return by_hand(inputs, at, manual->second);
  }
  return by_rule(inputs, quantity, at, inputs.tolerance)
      .transform([](const Paired& pair) { return Pairing{pair}; });
}

}  // namespace

std::optional<Pairing> pairing_of(const PairingInputs& inputs,
                                  const ProjectStationRef& run,
                                  const core::QuantityId& quantity) {
  const std::optional<core::Location> at = run_at(inputs, run, quantity);
  if (not at) {
    return std::nullopt;
  }
  return chosen_or_near(inputs, run, quantity, *at)
      .or_else([&]() -> std::optional<Pairing> {
        const core::Length reach =
            std::max(inputs.tolerance, default_pairing_tolerance);
        return NoneNear{.nearest =
                            nearest_distance(inputs, quantity, *at, reach)
                                .and_then([&](core::Length nearest) {
                                  return by_rule(inputs, quantity, *at,
                                                 nearest + inputs.tolerance);
                                })};
      });
}

std::vector<Paired> within_reach(const PairingInputs& inputs,
                                 const ProjectStationRef& run,
                                 const core::QuantityId& quantity) {
  const std::optional<core::Location> at = run_at(inputs, run, quantity);
  const std::optional<core::MercatorBox> box =
      at.and_then([&inputs](core::Location center) {
        return core::ground_box(center, inputs.tolerance);
      });
  if (not box) {
    return {};
  }
  std::vector<Candidate> found;
  for_each_source(inputs, quantity, [&](const auto& source) {
    source.index().for_each_in(*box, [&](std::uint32_t i) {
      const core::Length distance = core::distance(*at, source.at(i));
      if (distance > inputs.tolerance) {
        return;
      }
      if (const std::optional<PairedBy> step = source.step_of(i)) {
        found.push_back({.pair = {.station = source.ref(i),
                                  .distance = distance,
                                  .by = *step},
                         .rank = source.rank()});
      }
    });
  });
  std::ranges::sort(found, goes_before);
  return core::to_vector(found | std::views::transform(&Candidate::pair));
}

namespace {

/// The stations of `run` that can have `observed`, which is at `at`, as their
/// partner: those within the tolerance and those that the user paired with it.
/// In rising order, each once.
[[nodiscard]] std::vector<std::uint32_t> stations_to_ask(
    const PairingInputs& inputs, const PairingLayer& run,
    const StationRef& observed, core::Location at) {
  using Limits = std::numeric_limits<std::uint32_t>;
  const std::ranges::subrange of_run{
      inputs.manual.lower_bound({.layer = run.id, .station = Limits::min()}),
      inputs.manual.upper_bound({.layer = run.id, .station = Limits::max()})};
  std::vector<std::uint32_t> stations =
      core::filter_map(of_run, [&](const ManualPairs::value_type& pair) {
        return pair.second == observed and
                       pair.first.station < run.stations.size()
                   ? std::optional{pair.first.station}
                   : std::nullopt;
      });
  if (const auto box = core::ground_box(at, inputs.tolerance)) {
    run.places->index().for_each_in(
        *box, [&stations](std::uint32_t i) { stations.push_back(i); });
  }
  std::ranges::sort(stations);
  const auto repeated = std::ranges::unique(stations);
  stations.erase(repeated.begin(), repeated.end());
  return stations;
}

[[nodiscard]] std::vector<RunStation> stations_beside(
    const PairingInputs& inputs, const PairingLayer& run,
    const StationRef& observed, core::Location at,
    const core::QuantityId& quantity) {
  std::vector<RunStation> beside = core::filter_map(
      stations_to_ask(inputs, run, observed, at),
      [&](std::uint32_t i) -> std::optional<RunStation> {
        const ProjectStationRef station{.layer = run.id, .station = i};
        const std::optional<Pairing> pairing =
            chosen_or_near(inputs, station, quantity,
                           run.stations.location(core::StationIndex{i}));
        const auto* const pair =
            pairing ? std::get_if<Paired>(&*pairing) : nullptr;
        if (pair == nullptr or pair->station != observed) {
          return std::nullopt;
        }
        return RunStation{
            .station = station, .distance = pair->distance, .by = pair->by};
      });
  // Stable: the first of equally near stations stays first.
  std::ranges::stable_sort(beside, {}, [](const RunStation& s) {
    return std::pair{s.by != PairedBy::user, s.distance};
  });
  return beside;
}

}  // namespace

std::vector<RunBeside> runs_beside(const PairingInputs& inputs,
                                   const StationRef& observed,
                                   const core::QuantityId& quantity) {
  const auto at = partner_at(inputs, observed);
  if (not at or not says_what(quantity)) {
    return {};
  }
  return core::filter_map(
      inputs.layers, [&](const PairingLayer& run) -> std::optional<RunBeside> {
        if (run.role != LayerRole::model or not run.shown or
            run.stations.find(quantity) == nullptr) {
          return std::nullopt;
        }
        std::vector<RunStation> stations =
            stations_beside(inputs, run, observed, *at, quantity);
        return stations.empty()
                   ? std::nullopt
                   : std::optional{RunBeside{.layer = run.id,
                                             .stations = std::move(stations)}};
      });
}

const RunStation& drawn_station(
    const RunBeside& run,
    const std::optional<ProjectStationRef>& selected) noexcept {
  assert(not run.stations.empty());
  const auto found = selected ? std::ranges::find(run.stations, *selected,
                                                  &RunStation::station)
                              : run.stations.end();
  return found != run.stations.end() ? *found : run.stations.front();
}

std::vector<core::QuantityId> compared_quantities(const AdjustedTable& run) {
  std::vector<core::QuantityId> quantities = core::filter_map(
      run.series(),
      [](const AdjustedSeries& series) -> std::optional<core::QuantityId> {
        const core::QuantityId& quantity = series.meta().quantity();
        return says_what(quantity) and not core::is_direction(quantity)
                   ? std::optional{quantity}
                   : std::nullopt;
      });
  std::ranges::stable_partition(quantities, [](const core::QuantityId& q) {
    const auto* const registered = std::get_if<core::Quantity>(&q);
    return registered != nullptr and is_observed(*registered);
  });
  return quantities;
}

std::vector<core::QuantityId> quantities_beside(const PairingInputs& inputs,
                                                const StationRef& observed) {
  std::vector<core::QuantityId> beside;
  // A loop: a quantity that is there already is not looked for again.
  for (const PairingLayer& run : inputs.layers) {
    if (run.role != LayerRole::model or not run.shown) {
      continue;
    }
    std::ranges::copy_if(
        compared_quantities(run.stations), std::back_inserter(beside),
        [&](const core::QuantityId& quantity) {
          return not std::ranges::contains(beside, core::token(quantity),
                                           [](const core::QuantityId& q) {
                                             return core::token(q);
                                           }) and
                 not runs_beside(inputs, observed, quantity).empty();
        });
  }
  return beside;
}

std::optional<core::VerticalDatum> datum_to_follow(
    const PairingInputs& inputs, std::span<const RunBeside> runs,
    const core::QuantityId& quantity) {
  return core::find_map(runs, [&](const RunBeside& run) {
    const PairingLayer* const layer = layer_of(inputs, run.layer);
    const AdjustedSeries* const series =
        layer != nullptr ? layer->stations.find(quantity) : nullptr;
    const std::optional<core::VerticalDatum> datum =
        series != nullptr ? series->meta().datum() : std::nullopt;
    return datum and core::comparable_across_stations(*datum) ? datum
                                                              : std::nullopt;
  });
}

std::optional<MemberChoice> observed_choice(const PairingInputs& inputs,
                                            const StationRef& partner,
                                            const core::QuantityId& quantity,
                                            const WantedDatum& wanted) {
  using Out = std::optional<MemberChoice>;
  return std::visit(
      core::Overloaded{
          [&](const ProjectStationRef& ref) -> Out {
            const PairingLayer* const layer = layer_of(inputs, ref.layer);
            return partner_at(inputs, partner) and
                           layer->stations.find(quantity) != nullptr
                       ? Out{ProjectStation{.ref = ref}}
                       : std::nullopt;
          },
          [&]<io::CatalogProvider P>(const CatalogRef<P>& ref) -> Out {
            const auto entry = entry_of(inputs.gauges, ref);
            const auto* const registered =
                std::get_if<core::Quantity>(&quantity);
            return entry and registered != nullptr
                       ? observed_choice(**entry, *registered, wanted)
                       : std::nullopt;
          }},
      partner);
}

std::optional<core::TimeRange> run_times(const PairingInputs& inputs,
                                         const ProjectStationRef& run) {
  const PairingLayer* const layer = layer_of(inputs, run.layer);
  return layer != nullptr and run.station < layer->stations.size()
             ? layer->stations.times(core::StationIndex{run.station})
             : std::nullopt;
}

}  // namespace mov::view
