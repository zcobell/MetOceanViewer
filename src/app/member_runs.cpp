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

/// Two that are there and are of one station.
[[nodiscard]] bool same_station(const MemberRun& a,
                                const view::ProjectStationRef& station) {
  const auto* const lines = std::get_if<RunAtMember>(&a);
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

void MemberRuns::show(std::optional<view::LayerId> run) { run_ = run; }

const MemberRun* MemberRuns::of(MemberId id) const {
  const auto found = std::ranges::find(entries_, id, &Entry::id);
  return found != entries_.end() ? &found->run : nullptr;
}

bool MemberRuns::units_are_changing() const {
  return std::ranges::any_of(entries_, [](const Entry& entry) {
    return entry.on_its_way and entry.units and
           entry.units != entry.recipe.transform([](const Recipe& recipe) {
             return recipe.run.inputs.units;
           });
  });
}

bool MemberRuns::first_on_their_way() const {
  return std::ranges::any_of(entries_, [](const Entry& entry) {
    return entry.on_its_way and std::holds_alternative<Displaying>(entry.run);
  });
}

std::optional<MemberRuns::Entry> MemberRuns::wanted(
    const Member& member) const {
  const MemberState* const state = data_->state(member.id);
  const auto* const ready =
      state != nullptr ? std::get_if<Ready>(state) : nullptr;
  if (ready == nullptr or not run_) {
    return std::nullopt;
  }
  const auto of = [&member](MemberRun run) {
    return Entry{.id = member.id, .run = std::move(run)};
  };
  const std::shared_ptr<const view::DisplayedSeries>& shown =
      ready->shown->shared();
  const std::optional<core::QuantityId> quantity =
      view::compared_quantity(shown);
  if (not quantity) {
    return of(view::SitsOut{view::NoObservations{}});
  }
  const view::StationRef station = view::station_of(member.choice);
  const auto* const own = std::get_if<view::ProjectStationRef>(&station);
  if (own != nullptr and own->layer == *run_) {
    view::RunAnswer lines = view::own_run_lines(shown);
    return lines ? of(RunAtMember{.station = *own,
                                  .against = *quantity,
                                  .lines = *std::move(lines)})
                 : of(std::move(lines).error());
  }
  return std::visit(
      core::Overloaded{[&](const view::RunBeside& at) {
                         return beside(member.id, *ready, at, *quantity);
                       },
                       [&](view::Undecided) { return of(Displaying{}); },
                       [&](view::NoneNear) {
                         return of(view::SitsOut{view::NoStationOfRun{}});
                       }},
      view::run_beside(pairs_->inputs(), *run_, station, *quantity));
}

MemberRuns::Entry MemberRuns::beside(MemberId id, const Ready& ready,
                                     const view::RunBeside& at,
                                     const core::QuantityId& quantity) const {
  const view::ProjectStationRef station =
      view::drawn_station(at, std::nullopt).station;
  std::optional<ProjectSeries> series = series_of(*projects_, station);
  if (not series) {  // its layer has just gone
    return {.id = id, .run = view::SitsOut{view::NoStationOfRun{}}};
  }
  return {
      .id = id,
      .run = Displaying{},
      .recipe = Recipe{.member = ready.shown->shared(),
                       .station = station,
                       .run = {.source = *std::move(series),
                               .inputs = {.units = ready.inputs.choice.units,
                                          .column = std::nullopt}},
                       .against = at.against,
                       .quantity = quantity},
      .on_its_way = true};
}

bool MemberRuns::follow() {
  std::vector<Entry> before = std::exchange(entries_, {});
  std::vector<MemberId> to_make;
  bool changed = false;
  entries_ = core::filter_map(
      set_->members(),
      [&](const std::optional<Member>& member) -> std::optional<Entry> {
        std::optional<Entry> next =
            member ? wanted(*member) : std::optional<Entry>{};
        if (not next) {
          return std::nullopt;
        }
        const auto was = std::ranges::find(before, next->id, &Entry::id);
        if (not next->recipe) {
          changed = true;
          return next;
        }
        if (was != before.end() and was->recipe == next->recipe) {
          return std::move(*was);
        }
        changed = true;
        to_make.push_back(next->id);
        if (was != before.end() and
            same_station(was->run, next->recipe->station)) {
          next->run = std::move(was->run);
          next->units = was->units;
        }
        return next;
      });
  changed = changed or entries_.size() != before.size();
  drop_on_pool(std::move(before));
  // By value: what is made at once changes the entries.
  const auto entries = core::filter_map(entries_, [&](const Entry& entry) {
    return std::ranges::contains(to_make, entry.id) ? std::optional{entry}
                                                    : std::nullopt;
  });
  std::ranges::for_each(entries, [this](const Entry& entry) { make(entry); });
  return changed;
}

void MemberRuns::make(const Entry& entry) {
  if (not entry.recipe) {
    return;
  }
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [recipe = *entry.recipe]() -> MemberRun {
        const auto run = derive_series(recipe.run);
        view::RunAnswer lines = view::run_lines(
            recipe.member, run, recipe.against, recipe.quantity);
        if (not lines) {
          return std::move(lines).error();
        }
        return RunAtMember{.station = recipe.station,
                           .against = recipe.against,
                           .lines = *std::move(lines)};
      },
      [](fetch::Thrown thrown) noexcept -> MemberRun { return thrown; })
      .then(this, [this, id = entry.id,
                   recipe = *entry.recipe](QFuture<MemberRun> made) {
        on_made(id, recipe, providers::take_finished(made));
      });
}

void MemberRuns::on_made(MemberId id, const Recipe& recipe, MemberRun run) {
  const auto entry = std::ranges::find(entries_, id, &Entry::id);
  if (entry == entries_.end() or not entry->on_its_way or
      entry->recipe != recipe) {
    drop_on_pool(std::move(run));  // another one is wanted by now
    return;
  }
  drop_on_pool(std::exchange(entry->run, std::move(run)));
  entry->on_its_way = false;
  entry->units = recipe.run.inputs.units;
  Q_EMIT landed();
}

}  // namespace mov::app
