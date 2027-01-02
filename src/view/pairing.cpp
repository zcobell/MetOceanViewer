// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/pairing.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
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
#include "mov/core/provider/networks.hpp"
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
#include "mov/view/series_origin.hpp"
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

/// The gauges of a network; null while there are none.
template <io::CatalogProvider P>
[[nodiscard]] const SharedGauges<P>* gauges_of(const Gauges& gauges) {
  return std::get_if<SharedGauges<P>>(&std::get<NetworkGauges<P>>(gauges));
}

/// The entry of a network's gauge; null when no catalog has it (now).
template <io::CatalogProvider P>
[[nodiscard]] const io::CatalogEntry<P>* entry_of(const Gauges& gauges,
                                                  const CatalogRef<P>& ref) {
  const SharedGauges<P>* const network = gauges_of<P>(gauges);
  return network != nullptr ? network->catalog().find(ref.id) : nullptr;
}

/// What a network is asked for; nullopt for a quantity that only a file names,
/// which no network has.
[[nodiscard]] std::optional<GaugeSeries> asked_of_gauges(
    const ComparedWith& what) {
  using Out = std::optional<GaugeSeries>;
  return std::visit(
      core::Overloaded{
          [](const core::QuantityId& quantity) -> Out {
            const auto* const registered =
                std::get_if<core::Quantity>(&quantity);
            return registered != nullptr ? Out{GaugeSeries{*registered}}
                                         : std::nullopt;
          },
          [](PredictedTide tide) -> Out { return GaugeSeries{tide}; }},
      what);
}

/// The series of a file's layer that is compared with; null without one. The
/// tide is the gauges' alone.
[[nodiscard]] const AdjustedSeries* series_of(const PairingLayer& layer,
                                              const ComparedWith& what) {
  const auto* const quantity = std::get_if<core::QuantityId>(&what);
  return quantity != nullptr ? layer.stations().find(*quantity) : nullptr;
}

/// The days that `range` touches.
[[nodiscard]] core::ValidRange days_of(const core::TimeRange& range) {
  using std::chrono::floor;
  using Days = std::chrono::days;
  // The end is the first time that is not in it.
  return core::ValidRange::make(
             {.first = floor<Days>(range.begin()),
              .last = floor<Days>(range.end() - std::chrono::milliseconds{1})})
      .value();
}

/// What is looked for: a partner for a run's station.
struct Wanted {
  core::Location at;
  ComparedWith what;
  /// The time that the station covers.
  std::optional<core::TimeRange> range;
  /// The run's, where a gauge can have it.
  std::optional<RunDatum> datum;
};

/// The place, the times and the datum of `run`, when it is a run's station and
/// the run has a series of `quantity` that says what it measures.
[[nodiscard]] std::optional<Wanted> wanted_by(
    const PairingInputs& inputs, const ProjectStationRef& run,
    const core::QuantityId& quantity) {
  const PairingLayer* const layer = layer_of(inputs, run.layer);
  if (layer == nullptr or layer->role != LayerRole::model or
      run.station >= layer->stations().size() or not says_what(quantity)) {
    return std::nullopt;
  }
  const AdjustedSeries* const series = layer->stations().find(quantity);
  if (series == nullptr) {
    return std::nullopt;
  }
  const core::StationIndex station{run.station};
  return Wanted{.at = layer->stations().location(station),
                .what = compared_with(inputs, run.layer, quantity),
                .range = layer->stations().times(station),
                .datum = series->meta().datum().and_then(RunDatum::of)};
}

// ---- Where partners are looked for ----

// A source of partners for what one series is compared with: its stations'
// index, where station i is, what it can be (nullopt: it does not have that),
// its name, and its rank among sources whose stations are equally near; and
// whether it has that on the run's datum. `step` is the one by which its
// stations can be partners.

/// A layer of observations with a series of the quantity.
struct LayerSource {
  static constexpr PairedBy step = PairedBy::own_file;

  const PairingLayer* layer;
  const AdjustedSeries* series;
  /// The run's; nullopt for a run without a time.
  std::optional<core::TimeRange> time;

  [[nodiscard]] const core::PointIndex& index() const {
    return layer->placed.places().index();
  }
  [[nodiscard]] core::Location at(std::uint32_t i) const {
    return layer->stations().location(core::StationIndex{i});
  }
  [[nodiscard]] std::optional<std::variant<PairedBy, NotThen>> as(
      std::uint32_t i) const {
    using Out = std::optional<std::variant<PairedBy, NotThen>>;
    const AdjustedTable& stations = layer->stations();
    const core::StationIndex station{i};
    const bool ever = stations.has_value(station, *series);
    if (not ever or not time or stations.has_value(station, *series, *time)) {
      return ever ? Out{step} : std::nullopt;
    }
    return stations.times(station).transform([](const core::TimeRange& range) {
      return std::variant<PairedBy, NotThen>{NotThen{.days = days_of(range)}};
    });
  }
  [[nodiscard]] StationRef ref(std::uint32_t i) const {
    return ProjectStationRef{.layer = layer->id, .station = i};
  }
  /// Decision 157 is of gauges: of the user's own files the nearest.
  [[nodiscard]] static std::optional<RunDatum> on(std::uint32_t /*i*/) {
    return std::nullopt;
  }
  /// Layers are told apart by their ids, which are in the ref.
  [[nodiscard]] static std::size_t rank() noexcept { return 0; }
};

/// A network that has the series.
template <io::CatalogProvider P>
struct NetworkSource {
  static constexpr PairedBy step = ObservedOf<P>::catalog_knows
                                       ? PairedBy::known_gauge
                                       : PairedBy::possible_gauge;

  const SharedGauges<P>* gauges;
  GaugeSeries series;
  TimeAsked time;
  std::optional<RunDatum> datum;
  const PairingInputs* inputs;

  [[nodiscard]] const core::PointIndex& index() const {
    return gauges->index();
  }
  [[nodiscard]] const io::CatalogEntry<P>& entry(std::uint32_t i) const {
    return gauges->catalog().entries()[i];
  }
  [[nodiscard]] core::Location at(std::uint32_t i) const {
    return entry(i).station.location;
  }
  [[nodiscard]] std::optional<std::variant<PairedBy, NotThen>> as(
      std::uint32_t i) const {
    using Out = std::optional<std::variant<PairedBy, NotThen>>;
    return std::visit(
        core::Overloaded{[](NotOffered) -> Out { return std::nullopt; },
                         [](const NotThen& then) -> Out { return then; },
                         [&](Offered) -> Out {
                           return found_without(i) ? std::nullopt : Out{step};
                         }},
        ObservedOf<P>::offer(entry(i).caps, series, time));
  }
  [[nodiscard]] std::optional<RunDatum> on(std::uint32_t i) const {
    return datum and
                   ObservedOf<P>::has_datum(entry(i).caps, series, time, *datum)
               ? datum
               : std::nullopt;
  }
  /// Whether it was asked for a time around the run's, and had none.
  [[nodiscard]] bool found_without(std::uint32_t i) const {
    if (inputs->without.empty() or not time.range) {
      return false;
    }
    const auto found = inputs->without.find(
        {.gauge = CatalogRef<P>{.id = entry(i).station.id}, .series = series});
    return found != inputs->without.end() and
           std::ranges::any_of(
               found->second,
               [&then = *time.range](const core::TimeRange& asked) {
                 return asked.contains(then);
               });
  }
  [[nodiscard]] StationRef ref(std::uint32_t i) const {
    return CatalogRef<P>{.id = entry(i).station.id};
  }
  [[nodiscard]] std::size_t rank() const {
    return static_cast<std::size_t>(
        std::ranges::find(inputs->network_order, network_of<P>) -
        inputs->network_order.begin());
  }
};

/// Calls `f(source)` for each layer and each network that can have a partner.
template <class F>
void for_each_source(const PairingInputs& inputs, const Wanted& wanted, F f) {
  for (const PairingLayer& layer : inputs.layers) {
    const AdjustedSeries* const series = layer.role == LayerRole::observations
                                             ? series_of(layer, wanted.what)
                                             : nullptr;
    if (series != nullptr) {
      f(LayerSource{.layer = &layer, .series = series, .time = wanted.range});
    }
  }
  const std::optional<GaugeSeries> asked = asked_of_gauges(wanted.what);
  if (not asked) {
    return;
  }
  for_each_catalog_provider([&]<class P>() {
    const SharedGauges<P>* const gauges = gauges_of<P>(inputs.gauges);
    if (gauges != nullptr and ObservedOf<P>::has(*asked)) {
      f(NetworkSource<P>{
          .gauges = gauges,
          .series = *asked,
          .time = {.range = wanted.range,
                   .listed = gauges->catalog().header().generated},
          .datum = wanted.datum,
          .inputs = &inputs});
    }
  });
}

/// Whether a catalog that is still to come can have a partner of `step`.
[[nodiscard]] bool is_awaited(const PairingInputs& inputs, const Wanted& wanted,
                              PairedBy step) {
  const std::optional<GaugeSeries> asked = asked_of_gauges(wanted.what);
  return asked and core::any_of_types(core::AppNetworks{}, [&]<class P>() {
           return NetworkSource<P>::step == step and
                  std::holds_alternative<Pending>(
                      std::get<NetworkGauges<P>>(inputs.gauges)) and
                  ObservedOf<P>::has(*asked);
         });
}

/// A station that can be chosen, and its source's rank.
struct Candidate {
  Nearby station;
  std::size_t rank;
};

/// The rule's order, and the only place that has it: the step, with those last
/// that have the quantity at other times; a datum in common with the run; the
/// distance; and what decides a tie.
[[nodiscard]] bool goes_before(const Candidate& a, const Candidate& b) {
  const auto step = [](const Candidate& c) {
    const auto* const by = std::get_if<PairedBy>(&c.station.as);
    return std::pair{by == nullptr, by != nullptr ? *by : PairedBy{}};
  };
  const auto key = [&step](const Candidate& c) {
    return std::tuple{step(c), not c.station.on, c.station.distance, c.rank,
                      c.station.station};
  };
  return key(a) < key(b);
}

/// Calls `f(candidate)` for each station of `source` within `radius` that has
/// what is looked for.
template <class Source, class F>
void for_each_candidate(const Source& source, const Wanted& wanted,
                        core::Length radius, F f) {
  const auto box = core::ground_box(wanted.at, radius);
  if (not box) {
    return;
  }
  source.index().for_each_in(*box, [&](std::uint32_t i) {
    const core::Length distance = core::distance(wanted.at, source.at(i));
    if (distance > radius) {
      return;
    }
    if (const auto as = source.as(i)) {
      f(Candidate{.station = {.station = source.ref(i),
                              .distance = distance,
                              .as = *as,
                              .on = source.on(i)},
                  .rank = source.rank()});
    }
  });
}

/// The first candidate that is given to it, by goes_before.
struct First {
  std::optional<Candidate> best{};
  void operator()(const Candidate& candidate) {
    if (not best or goes_before(candidate, *best)) {
      best = candidate;
    }
  }
};

/// The nearest within the tolerance that can be a partner by `step`.
[[nodiscard]] std::optional<Pairing> by_step(const PairingInputs& inputs,
                                             const Wanted& wanted,
                                             PairedBy step) {
  if (is_awaited(inputs, wanted, step)) {
    return Undecided{};
  }
  First first;
  std::optional<core::Length> nearest;
  for_each_source(inputs, wanted, [&]<class Source>(const Source& source) {
    if (Source::step == step) {
      for_each_candidate(
          source, wanted, inputs.tolerance, [&](const Candidate& candidate) {
            if (std::holds_alternative<PairedBy>(candidate.station.as)) {
              first(candidate);
              const core::Length distance = candidate.station.distance;
              nearest = std::min(nearest.value_or(distance), distance);
            }
          });
    }
  });
  return first.best.transform([&](const Candidate& candidate) {
    const Nearby& station = candidate.station;
    return Pairing{Paired{.station = station.station,
                          .distance = station.distance,
                          .by = step,
                          .against = wanted.what,
                          .nearest_with = nearest < station.distance
                                              ? station.on
                                              : std::nullopt}};
  });
}

/// The steps that need no choice of the user, in the rule's order.
constexpr std::array rule_steps{PairedBy::own_file, PairedBy::known_gauge,
                                PairedBy::possible_gauge};

[[nodiscard]] Pairing by_rule(const PairingInputs& inputs,
                              const Wanted& wanted) {
  return core::find_map(
             rule_steps,
             [&](PairedBy step) { return by_step(inputs, wanted, step); })
      .value_or(NoneNear{});
}

/// Where a station is that can be a partner and has what is looked for, now or
/// at other times; NotOffered where it has it not; or why it is none.
using Chosen = std::variant<core::Location, NotOffered, Pending, WhyGone>;

[[nodiscard]] Chosen look_up(const PairingInputs& inputs,
                             const StationRef& partner,
                             const ComparedWith& what) {
  return std::visit(
      core::Overloaded{
          [&](const ProjectStationRef& ref) -> Chosen {
            const PairingLayer* const layer = layer_of(inputs, ref.layer);
            if (layer == nullptr or ref.station >= layer->stations().size()) {
              return WhyGone::layer_removed;
            }
            if (layer->role == LayerRole::model) {
              return WhyGone::used_as_run;
            }
            const core::StationIndex station{ref.station};
            const AdjustedSeries* const series = series_of(*layer, what);
            if (series == nullptr or
                not layer->stations().has_value(station, *series)) {
              return NotOffered{};
            }
            return layer->stations().location(station);
          },
          [&]<io::CatalogProvider P>(const CatalogRef<P>& ref) -> Chosen {
            const auto& network = std::get<NetworkGauges<P>>(inputs.gauges);
            if (std::holds_alternative<Pending>(network)) {
              return Pending{};
            }
            if (std::holds_alternative<Unavailable>(network)) {
              return WhyGone::no_catalog;
            }
            const io::CatalogEntry<P>* const entry =
                entry_of(inputs.gauges, ref);
            if (entry == nullptr) {
              return WhyGone::not_in_catalog;
            }
            const std::optional<GaugeSeries> asked = asked_of_gauges(what);
            const bool has_it =
                asked and
                not std::holds_alternative<NotOffered>(ObservedOf<P>::offer(
                    entry->caps, *asked,
                    {.range = std::nullopt, .listed = core::Time{}}));
            return has_it ? Chosen{entry->station.location}
                          : Chosen{NotOffered{}};
          }},
      partner);
}

/// The pair that the user chose; the rule's where the chosen station does not
/// have the quantity.
[[nodiscard]] Pairing by_hand(const PairingInputs& inputs, const Wanted& wanted,
                              const std::optional<StationRef>& chosen) {
  if (not chosen) {
    return UnpairedByUser{};
  }
  return std::visit(
      core::Overloaded{[&](const core::Location& at) -> Pairing {
                         return Paired{
                             .station = *chosen,
                             .distance = core::distance(wanted.at, at),
                             .by = PairedBy::user,
                             .against = wanted.what};
                       },
                       [&](NotOffered) { return by_rule(inputs, wanted); },
                       [](Pending) -> Pairing { return Undecided{}; },
                       [&](WhyGone why) -> Pairing {
                         return PairGone{.chosen = *chosen, .why = why};
                       }},
      look_up(inputs, *chosen, wanted.what));
}

}  // namespace

ComparedWith compared_with(const PairingInputs& inputs, LayerId run,
                           const core::QuantityId& quantity) {
  return quantity == core::QuantityId{core::Quantity::water_level} and
                 inputs.against_tide.contains(run)
             ? ComparedWith{PredictedTide{}}
             : ComparedWith{quantity};
}

std::optional<Pairing> pairing_of(const PairingInputs& inputs,
                                  const ProjectStationRef& run,
                                  const core::QuantityId& quantity) {
  return wanted_by(inputs, run, quantity).transform([&](const Wanted& wanted) {
    const auto manual = inputs.manual.find(run);
    return manual != inputs.manual.end()
               ? by_hand(inputs, wanted, manual->second)
               : by_rule(inputs, wanted);
  });
}

std::optional<Pairing> pairing_by_rule(const PairingInputs& inputs,
                                       const ProjectStationRef& run,
                                       const core::QuantityId& quantity) {
  return wanted_by(inputs, run, quantity).transform([&](const Wanted& wanted) {
    return by_rule(inputs, wanted);
  });
}

std::vector<Nearby> within_reach(const PairingInputs& inputs,
                                 const ProjectStationRef& run,
                                 const core::QuantityId& quantity) {
  const std::optional<Wanted> wanted = wanted_by(inputs, run, quantity);
  if (not wanted) {
    return {};
  }
  std::vector<Candidate> found;
  for_each_source(inputs, *wanted, [&](const auto& source) {
    for_each_candidate(source, *wanted, inputs.tolerance,
                       [&found](const Candidate& c) { found.push_back(c); });
  });
  std::ranges::sort(found, goes_before);
  return core::to_vector(found | std::views::transform(&Candidate::station));
}

std::optional<Nearby> nearest_beyond(const PairingInputs& inputs,
                                     const ProjectStationRef& run,
                                     const core::QuantityId& quantity) {
  const std::optional<Wanted> wanted = wanted_by(inputs, run, quantity);
  if (not wanted) {
    return std::nullopt;
  }
  // Farther than any two points of the plane are apart.
  constexpr core::MercatorDistance whole_world =
      *core::MercatorDistance::in_world_widths(2.0);
  const core::MercatorPoint center = core::to_mercator(wanted->at);
  // The nearest on the map's plane is near on the ground too, and an index
  // finds it without asking all of them.
  std::optional<core::Length> reach;
  for_each_source(inputs, *wanted, [&](const auto& source) {
    if (const auto hit = source.index().nearest_in_mercator(
            center, whole_world,
            [&source](std::uint32_t i) { return source.as(i).has_value(); })) {
      const core::Length distance =
          core::distance(wanted->at, source.at(hit->index));
      reach = std::min(reach.value_or(distance), distance);
    }
  });
  if (not reach) {
    return std::nullopt;
  }
  // So the nearest on the ground is no farther than that.
  for_each_source(inputs, *wanted, [&](const auto& source) {
    if (const auto hit = core::nearest_on_ground(
            source.index(), wanted->at, *reach,
            [&source](std::uint32_t i) { return source.at(i); },
            [&source](std::uint32_t i) { return source.as(i).has_value(); })) {
      reach = hit->distance;
    }
  });
  First first;
  for_each_source(inputs, *wanted, [&](const auto& source) {
    for_each_candidate(source, *wanted, *reach + inputs.tolerance,
                       std::ref(first));
  });
  return first.best.transform([](const Candidate& c) { return c.station; });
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
                       pair.first.station < run.stations().size()
                   ? std::optional{pair.first.station}
                   : std::nullopt;
      });
  if (const auto box = core::ground_box(at, inputs.tolerance)) {
    run.placed.places().index().for_each_in(
        *box, [&stations](std::uint32_t i) { stations.push_back(i); });
  }
  std::ranges::sort(stations);
  const auto repeated = std::ranges::unique(stations);
  stations.erase(repeated.begin(), repeated.end());
  return stations;
}

/// Whether `run` is a run with a series of `quantity`.
[[nodiscard]] bool compares(const PairingLayer& run,
                            const core::QuantityId& quantity) {
  return run.role == LayerRole::model and
         run.stations().find(quantity) != nullptr;
}

/// Whether a station of `run` that has no pair yet can have `observed`.
[[nodiscard]] bool may_stand_beside(const PairingInputs& inputs,
                                    const PairingLayer& run,
                                    const StationRef& observed,
                                    const core::QuantityId& quantity) {
  if (not compares(run, quantity)) {
    return false;
  }
  const Chosen found =
      look_up(inputs, observed, compared_with(inputs, run.id, quantity));
  const auto* const at = std::get_if<core::Location>(&found);
  return at != nullptr and
         std::ranges::any_of(
             stations_to_ask(inputs, run, observed, *at), [&](std::uint32_t i) {
               const std::optional<Pairing> pairing = pairing_of(
                   inputs, {.layer = run.id, .station = i}, quantity);
               return pairing and std::holds_alternative<Undecided>(*pairing);
             });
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
            pairing_of(inputs, station, quantity);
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

/// The stations of `run` that have `observed` as their partner; nullopt
/// without one.
[[nodiscard]] std::optional<RunBeside> beside_in(
    const PairingInputs& inputs, const PairingLayer& run,
    const StationRef& observed, const core::QuantityId& quantity) {
  if (not compares(run, quantity)) {
    return std::nullopt;
  }
  const ComparedWith against = compared_with(inputs, run.id, quantity);
  const Chosen found = look_up(inputs, observed, against);
  const auto* const at = std::get_if<core::Location>(&found);
  if (at == nullptr) {
    return std::nullopt;
  }
  std::vector<RunStation> stations =
      stations_beside(inputs, run, observed, *at, quantity);
  return stations.empty()
             ? std::nullopt
             : std::optional{RunBeside{.layer = run.id,
                                       .against = against,
                                       .stations = std::move(stations)}};
}

}  // namespace

std::vector<RunBeside> shown_runs_beside(const PairingInputs& inputs,
                                         const StationRef& observed,
                                         const core::QuantityId& quantity) {
  if (not says_what(quantity)) {
    return {};
  }
  return core::filter_map(
      inputs.layers, [&](const PairingLayer& run) -> std::optional<RunBeside> {
        return run.shown ? beside_in(inputs, run, observed, quantity)
                         : std::nullopt;
      });
}

PairingInputs led_by(PairingInputs inputs, LayerId run) {
  std::ranges::for_each(inputs.layers, [run](PairingLayer& layer) {
    layer.shown = layer.id == run;
  });
  return inputs;
}

BesideInRun run_beside(const PairingInputs& inputs, LayerId run,
                       const StationRef& observed,
                       const core::QuantityId& quantity) {
  const PairingLayer* const layer = layer_of(inputs, run);
  if (layer == nullptr or not says_what(quantity)) {
    return NoneNear{};
  }
  if (auto beside = beside_in(inputs, *layer, observed, quantity)) {
    return *std::move(beside);
  }
  return may_stand_beside(inputs, *layer, observed, quantity)
             ? BesideInRun{Undecided{}}
             : BesideInRun{NoneNear{}};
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
  enum class Rank : std::uint8_t { observed, other, component };
  const auto is_component = [&run](const AdjustedSeries& series) {
    return std::ranges::any_of(run.series(), [&series](const auto& other) {
      return not core::is_direction(other.meta().quantity()) and
             is_computed_from(other.origin(), series.origin());
    });
  };
  const auto rank_of = [&is_component](const AdjustedSeries& series) {
    const auto* const registered =
        std::get_if<core::Quantity>(&series.meta().quantity());
    if (registered != nullptr and is_observed(*registered)) {
      return Rank::observed;
    }
    return is_component(series) ? Rank::component : Rank::other;
  };
  const auto of_rank = [&](Rank rank) {
    return core::to_vector(
        run.series() | std::views::filter([&, rank](const auto& series) {
          const core::QuantityId& quantity = series.meta().quantity();
          return says_what(quantity) and not core::is_direction(quantity) and
                 rank_of(series) == rank;
        }) |
        std::views::transform([](const AdjustedSeries& series) {
          return series.meta().quantity();
        }));
  };
  return core::to_vector(std::array{of_rank(Rank::observed),
                                    of_rank(Rank::other),
                                    of_rank(Rank::component)} |
                         std::views::join);
}

std::vector<core::QuantityId> quantities_beside(const PairingInputs& inputs,
                                                const StationRef& observed) {
  const auto token = [](const core::QuantityId& q) { return core::token(q); };
  std::vector<core::QuantityId> quantities;
  // A loop: distinct in the order of their first run, which no algorithm keeps.
  for (const PairingLayer& run : inputs.layers) {
    if (run.role != LayerRole::model or not run.shown) {
      continue;
    }
    for (core::QuantityId& quantity : compared_quantities(run.stations())) {
      if (not std::ranges::contains(quantities, token(quantity), token)) {
        quantities.push_back(std::move(quantity));
      }
    }
  }
  std::erase_if(quantities, [&](const core::QuantityId& quantity) {
    return shown_runs_beside(inputs, observed, quantity).empty();
  });
  return quantities;
}

namespace {

/// The datums of the runs beside `observed`, in the layers' order, that a gauge
/// can be asked for. Beside a tide they are those of the water levels.
[[nodiscard]] std::vector<RunDatum> datums_beside(const PairingInputs& inputs,
                                                  const StationRef& observed,
                                                  const ComparedWith& what) {
  const auto* const same = std::get_if<core::QuantityId>(&what);
  const core::QuantityId quantity =
      same != nullptr ? *same : core::QuantityId{core::Quantity::water_level};
  return core::filter_map(
      shown_runs_beside(inputs, observed, quantity), [&](const RunBeside& run) {
        const PairingLayer* const layer = layer_of(inputs, run.layer);
        const AdjustedSeries* const series =
            layer != nullptr ? layer->stations().find(quantity) : nullptr;
        return (series != nullptr ? series->meta().datum() : std::nullopt)
            .and_then(RunDatum::of);
      });
}

}  // namespace

std::optional<ObservedChoice> observed_choice(
    const PairingInputs& inputs, const StationRef& partner,
    const ComparedWith& what, const core::TimeRange& range,
    const std::optional<core::coops::Datum>& picked) {
  using Out = std::optional<ObservedChoice>;
  return std::visit(
      core::Overloaded{
          [&](const ProjectStationRef& ref) -> Out {
            return std::holds_alternative<core::Location>(
                       look_up(inputs, partner, what))
                       ? Out{ObservedChoice{.first =
                                                ProjectStation{.ref = ref}}}
                       : std::nullopt;
          },
          [&]<io::CatalogProvider P>(const CatalogRef<P>& ref) -> Out {
            const io::CatalogEntry<P>* const entry =
                entry_of(inputs.gauges, ref);
            const std::optional<GaugeSeries> asked = asked_of_gauges(what);
            if (entry == nullptr or not asked) {
              return std::nullopt;
            }
            const SharedGauges<P>* const network = gauges_of<P>(inputs.gauges);
            return ObservedOf<P>::choice(
                *entry, *asked,
                {.range = range,
                 .listed = network->catalog().header().generated},
                {.picked = picked,
                 .runs = datums_beside(inputs, partner, what)});
          }},
      partner);
}

DatumBeside datum_beside(const PairingInputs& inputs, const StationRef& gauge,
                         const core::TimeRange& range) {
  const core::QuantityId water_level{core::Quantity::water_level};
  const std::vector<RunBeside> runs =
      shown_runs_beside(inputs, gauge, water_level);
  const std::optional<ObservedChoice> asked =
      runs.empty() ? std::nullopt
                   : observed_choice(inputs, gauge, runs.front().against, range,
                                     std::nullopt);
  const auto* const choice =
      asked ? std::get_if<CoopsChoice>(&asked->first) : nullptr;
  if (choice != nullptr and choice->datum_by() == DatumBy::follows_run) {
    return choice->datum().datum;
  }
  const bool undecided =
      std::holds_alternative<CatalogRef<core::provider::Coops>>(gauge) and
      std::ranges::any_of(inputs.layers, [&](const PairingLayer& run) {
        return run.shown and may_stand_beside(inputs, run, gauge, water_level);
      });
  return undecided ? DatumBeside{Undecided{}} : DatumBeside{NoDatumBeside{}};
}

std::optional<core::TimeRange> run_times(const PairingInputs& inputs,
                                         const ProjectStationRef& run) {
  const PairingLayer* const layer = layer_of(inputs, run.layer);
  return layer != nullptr and run.station < layer->stations().size()
             ? layer->stations().times(core::StationIndex{run.station})
             : std::nullopt;
}

}  // namespace mov::view
