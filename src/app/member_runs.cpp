// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/member_runs.hpp"

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <algorithm>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// Whether `run` has the lines of `station`.
[[nodiscard]] bool is_of(const MemberRun& run,
                         const view::ProjectStationRef& station) {
  const auto* const lines = std::get_if<RunAtMember>(&run);
  return lines != nullptr and lines->station == station;
}

}  // namespace

MemberStanding standing(const MemberRun& run, const view::Measure& measure,
                        const std::optional<core::TimeRange>& range) {
  return std::visit(
      core::Overloaded{
          [](Displaying) -> MemberStanding { return Displaying{}; },
          [](const view::SitsOut& why) -> MemberStanding { return why; },
          [](fetch::Thrown) -> MemberStanding {
            return Failed{.failure = {.error = fetch::TaskFailed{},
                                      .unit = std::nullopt}};
          },
          [&](const RunAtMember& at) -> MemberStanding {
            auto series = view::run_series(measure, at.lines);
            if (not series) {
              return std::move(series).error();
            }
            return drawn_in(*std::move(series), range);
          }},
      run);
}

MemberRuns::MemberRuns(Sources sources, QObject* parent)
    : QObject{parent},
      set_{&sources.set},
      data_{&sources.data},
      pairs_{&sources.pairs},
      projects_{&sources.projects} {}

MemberRuns::~MemberRuns() = default;

const MemberRun* MemberRuns::of(MemberId id) const {
  static const MemberRun on_its_way{Displaying{}};
  const auto found = std::ranges::find(entries_, id, &Entry::id);
  if (found == entries_.end()) {
    return nullptr;
  }
  return std::visit(
      core::Overloaded{[](const Settled& as_it_is) { return &as_it_is.run; },
                       [](const Made& made) { return &made.run; },
                       [](const Making& making) {
                         return making.held ? &making.held->run : &on_its_way;
                       }},
      found->state);
}

bool MemberRuns::units_are_changing() const {
  return std::ranges::any_of(entries_, [](const Entry& entry) {
    const auto* const making = std::get_if<Making>(&entry.state);
    return making != nullptr and making->held and
           making->held->units != making->recipe->run.inputs.units;
  });
}

bool MemberRuns::first_on_their_way() const {
  return std::ranges::any_of(entries_, [](const Entry& entry) {
    const auto* const making = std::get_if<Making>(&entry.state);
    return making != nullptr and not making->held;
  });
}

std::shared_ptr<const MemberRuns::Recipe> MemberRuns::recipe_of(
    const Entry& entry) {
  using Out = std::shared_ptr<const Recipe>;
  return std::visit(
      core::Overloaded{[](const Settled&) { return Out{}; },
                       [](const auto& made) { return made.recipe; }},
      entry.state);
}

std::optional<MemberRuns::Held> MemberRuns::held_of(
    Entry before, const view::ProjectStationRef& station) {
  auto held = std::visit(
      core::Overloaded{[](const Settled&) { return std::optional<Held>{}; },
                       [](Made&& made) {
                         const core::UnitSystem units =
                             made.recipe->run.inputs.units;
                         return std::optional{
                             Held{.run = std::move(made).run, .units = units}};
                       },
                       [](Making&& making) { return std::move(making).held; }},
      std::move(before).state);
  return held and is_of(held->run, station) ? std::move(held) : std::nullopt;
}

std::optional<MemberRuns::Wanted> MemberRuns::wanted(
    const Member& member) const {
  const MemberState* const state = data_->state(member.id);
  const auto* const ready =
      state != nullptr ? std::get_if<Ready>(state) : nullptr;
  if (ready == nullptr or not run_) {
    return std::nullopt;
  }
  const std::shared_ptr<const view::DisplayedSeries>& shown =
      ready->shown->shared();
  const auto quantity = view::compared_quantity(shown);
  if (not quantity) {
    return MemberRun{quantity.error()};
  }
  const view::StationRef station = view::station_of(member.choice);
  const auto* const own = std::get_if<view::ProjectStationRef>(&station);
  if (own != nullptr and own->layer == *run_) {
    view::RunAnswer lines = view::own_run_lines(shown);
    return lines ? MemberRun{RunAtMember{.station = *own,
                                         .against = *quantity,
                                         .lines = *std::move(lines)}}
                 : MemberRun{std::move(lines).error()};
  }
  return std::visit(
      core::Overloaded{
          [&](const view::RunBeside& at) -> Wanted {
            return beside(*ready, at, *quantity);
          },
          [](view::Undecided) -> Wanted { return MemberRun{Displaying{}}; },
          [](view::NoneNear) -> Wanted {
            return MemberRun{view::SitsOut{view::NoStationOfRun{}}};
          }},
      view::run_beside(pairs_->inputs(), *run_, station, *quantity));
}

MemberRuns::Wanted MemberRuns::beside(const Ready& ready,
                                      const view::RunBeside& at,
                                      const core::QuantityId& quantity) const {
  const view::ProjectStationRef station =
      view::drawn_station(at, std::nullopt).station;
  std::optional<ProjectSeries> series = series_of(*projects_, station);
  if (not series) {  // its layer has just gone
    return MemberRun{view::SitsOut{view::NoStationOfRun{}}};
  }
  return std::make_shared<const Recipe>(
      Recipe{.member = ready.shown->shared(),
             .station = station,
             .run = {.source = *std::move(series),
                     .inputs = {.units = ready.inputs.choice.units,
                                .column = std::nullopt}},
             .against = at.against,
             .quantity = quantity});
}

bool MemberRuns::follow(std::optional<view::LayerId> run) {
  run_ = run;
  std::vector<Entry> before = std::exchange(entries_, {});
  // What is to be made: apart from the entries, which change when it is made at
  // once.
  std::vector<std::pair<MemberId, std::shared_ptr<const Recipe>>> to_make;
  bool changed = false;
  const auto entry_of = [&](MemberId id, Wanted next) -> Entry {
    const auto found = std::ranges::find(before, id, &Entry::id);
    Entry* const was = found != before.end() ? &*found : nullptr;
    return std::visit(
        core::Overloaded{
            [&](MemberRun&& as_it_is) -> Entry {
              const auto* const settled =
                  was != nullptr ? std::get_if<Settled>(&was->state) : nullptr;
              changed =
                  changed or settled == nullptr or settled->run != as_it_is;
              return {.id = id, .state = Settled{std::move(as_it_is)}};
            },
            [&](const std::shared_ptr<const Recipe>& recipe) -> Entry {
              const std::shared_ptr<const Recipe> made =
                  was != nullptr ? recipe_of(*was) : nullptr;
              if (made != nullptr and *made == *recipe) {
                return std::move(*was);
              }
              changed = true;
              to_make.emplace_back(id, recipe);
              return {.id = id,
                      .state = Making{.recipe = recipe,
                                      .held = was != nullptr
                                                  ? held_of(std::move(*was),
                                                            recipe->station)
                                                  : std::nullopt}};
            }},
        std::move(next));
  };
  entries_ = core::filter_map(
      set_->members(), [&](const std::optional<Member>& member) {
        return member.and_then([&](const Member& m) {
          return wanted(m).transform(
              [&](Wanted next) { return entry_of(m.id, std::move(next)); });
        });
      });
  changed = changed or entries_.size() != before.size();
  drop_on_pool(std::move(before));
  std::ranges::for_each(
      to_make, [this](const auto& one) { make(one.first, one.second); });
  return changed;
}

void MemberRuns::make(MemberId id,
                      const std::shared_ptr<const Recipe>& recipe) {
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [recipe]() -> MemberRun {
        view::RunAnswer lines =
            view::run_lines(recipe->member, derive_series(recipe->run),
                            recipe->against, recipe->quantity);
        if (not lines) {
          return std::move(lines).error();
        }
        return RunAtMember{.station = recipe->station,
                           .against = recipe->against,
                           .lines = *std::move(lines)};
      },
      [](fetch::Thrown thrown) noexcept -> MemberRun { return thrown; })
      .then(this, [this, id, recipe](QFuture<MemberRun> made) {
        on_made(id, recipe, providers::take_finished(made));
      });
}

void MemberRuns::on_made(MemberId id,
                         const std::shared_ptr<const Recipe>& recipe,
                         MemberRun run) {
  const auto entry = std::ranges::find(entries_, id, &Entry::id);
  if (entry == entries_.end() or recipe_of(*entry) != recipe) {
    drop_on_pool(std::move(run));  // another one is wanted by now
    return;
  }
  drop_on_pool(std::exchange(entry->state,
                             Made{.recipe = recipe, .run = std::move(run)}));
  Q_EMIT landed();
}

}  // namespace mov::app
