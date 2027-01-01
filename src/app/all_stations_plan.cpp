// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_plan.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/pair_question.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] const view::PairingLayer* run_in(
    const view::PairingInputs& inputs, view::LayerId run) {
  const auto found =
      std::ranges::find(inputs.layers, run, &view::PairingLayer::id);
  return found != inputs.layers.end() and found->role == view::LayerRole::model
             ? &*found
             : nullptr;
}

/// Whether the gauge of `question` answered that it has nothing of all of
/// `time`.
[[nodiscard]] bool is_without(const view::PairingInputs& inputs,
                              const PairQuestion& question,
                              const core::TimeRange& time) {
  const auto found = inputs.without.find(question.series);
  return found != inputs.without.end() and
         std::ranges::any_of(found->second,
                             [&time](const core::TimeRange& none) {
                               return none.contains(time);
                             });
}

/// Where the gauge's data of `pair` are.
[[nodiscard]] GaugeData data_of(const AllStationsAsked& asked,
                                const StationPair& pair,
                                const std::optional<core::TimeRange>& within) {
  if (not within) {
    return NothingModeled{};
  }
  if (std::holds_alternative<view::ProjectStationRef>(pair.gauge.station)) {
    return InFile{};
  }
  // Chosen for all of its time, as Details chooses: so both have one datum.
  auto question =
      pair_question(asked.inputs, pair.gauge, pair.covers, asked.picked);
  if (not question) {
    return NotThatTime{};
  }
  if (is_without(asked.inputs, *question, pair.covers)) {
    return KnownToHaveNone{};
  }
  // A row shows no prediction.
  question->choice = view::measured_alone(question->choice);
  question->range = *within;
  return *std::move(question);
}

[[nodiscard]] GaugeTask task_of(const AllStationsAsked& asked,
                                const StationPair& pair) {
  const auto within = time_compared(asked.time, pair.covers);
  GaugeTask task{.gauge = pair.gauge.station,
                 .covers = pair.covers,
                 .data = data_of(asked, pair, within),
                 .within = within.value_or(pair.covers),
                 .pairs = {},
                 .requests = 0};
  if (const auto* const question = std::get_if<PairQuestion>(&task.data)) {
    task.requests = requests_of(*question, asked.now);
  }
  return task;
}

/// The tasks of `pairs`: those of one gauge over one time are one.
[[nodiscard]] std::vector<GaugeTask> gauge_tasks(
    const AllStationsAsked& asked, std::span<const StationPair> pairs) {
  const auto key = [&pairs](std::size_t place) {
    const StationPair& pair = pairs[place];
    return std::tuple{pair.gauge.station, pair.covers.begin(),
                      pair.covers.end()};
  };
  using Key = decltype(key(0));
  std::map<Key, std::size_t> known;
  std::vector<GaugeTask> tasks;
  std::ranges::for_each(
      std::views::iota(std::size_t{0}, pairs.size()), [&](std::size_t place) {
        const auto [at, is_new] = known.try_emplace(key(place), tasks.size());
        if (is_new) {
          tasks.push_back(task_of(asked, pairs[place]));
        }
        tasks[at->second].pairs.push_back(place);
      });
  return tasks;
}

/// What is asked for each of the pairs of `plan`; null for nothing.
[[nodiscard]] std::vector<const PairQuestion*> questions_of(
    const AllStationsPlan& plan) {
  std::vector<const PairQuestion*> questions(plan.pairs.size());
  std::ranges::for_each(plan.tasks, [&questions](const GaugeTask& task) {
    std::ranges::for_each(task.pairs, [&](std::size_t place) {
      questions[place] = std::get_if<PairQuestion>(&task.data);
    });
  });
  return questions;
}

/// From the first time of `so_far` and `pair` to the last.
[[nodiscard]] std::optional<core::TimeRange> joined(
    const std::optional<core::TimeRange>& so_far, const StationPair& pair) {
  const core::TimeRange& next = pair.covers;
  return so_far ? core::TimeRange::make(std::min(so_far->begin(), next.begin()),
                                        std::max(so_far->end(), next.end()))
                      .value_or(next)
                : next;
}

/// The layers whose values `pairs` of `run` are of, each once.
[[nodiscard]] std::vector<std::pair<view::LayerId, view::AdjustedTable>>
layers_of(const view::PairingInputs& inputs, view::LayerId run,
          std::span<const StationPair> pairs) {
  const auto is_used = [&](const view::PairingLayer& layer) {
    return layer.id == run or
           std::ranges::any_of(pairs, [&layer](const StationPair& pair) {
             const auto* const of_file =
                 std::get_if<view::ProjectStationRef>(&pair.gauge.station);
             return of_file != nullptr and of_file->layer == layer.id;
           });
  };
  return core::to_vector(
      inputs.layers | std::views::filter(is_used) |
      std::views::transform([](const view::PairingLayer& layer) {
        return std::pair{layer.id, layer.stations()};
      }));
}

}  // namespace

std::optional<core::TimeRange> time_compared(const TimeToCompare& time,
                                             const core::TimeRange& covers) {
  // The end of a range is not in it.
  const auto end = time.to.transform(
      [](core::Time last) { return last + std::chrono::milliseconds{1}; });
  const auto within = core::TimeRange::make(
      std::max(time.from.value_or(covers.begin()), covers.begin()),
      std::min(end.value_or(covers.end()), covers.end()));
  return within ? std::optional{*within} : std::nullopt;
}

StationPairs::StationPairs(const view::PairingInputs& inputs,
                           core::QuantityId quantity)
    : inputs_{&inputs}, quantity_{std::move(quantity)} {
  if (not inputs.without.empty()) {
    before_ = inputs;
    before_->without.clear();
  }
}

std::optional<StationPair> StationPairs::of(
    const view::ProjectStationRef& run) const {
  const auto paired = [&](const view::PairingInputs& inputs) {
    const auto pairing = view::pairing_of(inputs, run, quantity_);
    const auto* const found =
        pairing ? std::get_if<view::Paired>(&*pairing) : nullptr;
    return found != nullptr ? std::optional{*found} : std::nullopt;
  };
  return paired(*inputs_)
      .or_else([&] { return before_.and_then(paired); })
      .and_then([&](const view::Paired& gauge) {
        return view::run_times(*inputs_, run)
            .transform([&](const core::TimeRange& covers) {
              return StationPair{.run = run, .gauge = gauge, .covers = covers};
            });
      });
}

std::size_t add_to_task(AllStationsPlan& plan, const AllStationsAsked& asked,
                        std::size_t place) {
  const StationPair& pair = plan.pairs[place];
  const auto found =
      std::ranges::find_if(plan.tasks, [&pair](const GaugeTask& task) {
        return task.gauge == pair.gauge.station and task.covers == pair.covers;
      });
  const auto at =
      static_cast<std::size_t>(std::distance(plan.tasks.begin(), found));
  if (found == plan.tasks.end()) {
    plan.tasks.push_back(task_of(asked, pair));
  }
  plan.tasks[at].pairs.push_back(place);
  return at;
}

AllStationsPlan over_another_time(AllStationsPlan plan,
                                  const AllStationsAsked& asked) {
  plan.tasks = gauge_tasks(asked, plan.pairs);
  return plan;
}

std::optional<AllStationsPlan> all_stations_plan(
    const AllStationsAsked& asked) {
  const view::PairingLayer* const run = run_in(asked.inputs, asked.run);
  if (run == nullptr) {
    return std::nullopt;
  }
  const auto quantities = view::compared_quantities(run->stations());
  if (quantities.empty()) {
    return std::nullopt;
  }
  const core::QuantityId& quantity = quantities.front();
  const view::AdjustedSeries* const series = run->stations().find(quantity);
  const auto stations =
      std::views::iota(std::uint32_t{0},
                       static_cast<std::uint32_t>(run->stations().size())) |
      std::views::transform([&](std::uint32_t station) {
        return view::ProjectStationRef{.layer = asked.run, .station = station};
      });
  const StationPairs pairs{asked.inputs, quantity};
  AllStationsPlan plan{
      .quantity = quantity,
      .title = series != nullptr ? view::quantity_title(series->meta())
                                 : std::string{},
      .datum = series != nullptr ? series->meta().datum() : std::nullopt,
      .against = view::compared_with(asked.inputs, asked.run, quantity),
      .stations = run->stations().size(),
      .pairs =
          core::filter_map(stations,
                           [&pairs](const view::ProjectStationRef& station) {
                             return pairs.of(station);
                           }),
      .tasks = {},
      .covers = {},
      .lists_awaited = std::apply(
          [](const auto&... gauges) {
            return (std::holds_alternative<view::Pending>(gauges) or ...);
          },
          asked.inputs.gauges),
      .layers = {}};
  plan.tasks = gauge_tasks(asked, plan.pairs);
  plan.covers = std::ranges::fold_left(
      plan.pairs, std::optional<core::TimeRange>{}, joined);
  plan.layers = layers_of(asked.inputs, asked.run, plan.pairs);
  return plan;
}

bool same_pairs(const AllStationsPlan& a, const AllStationsPlan& b) {
  // Only of two that ask can the questions differ.
  return a.quantity == b.quantity and a.pairs == b.pairs and
         a.layers == b.layers and
         std::ranges::equal(
             questions_of(a), questions_of(b),
             [](const PairQuestion* one, const PairQuestion* other) {
               return one == nullptr or other == nullptr or
                      same_series(*one, *other);
             });
}

}  // namespace mov::app
