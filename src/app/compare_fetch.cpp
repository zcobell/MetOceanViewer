// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_fetch.hpp"

#include <QFuture>
#include <QObject>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/query.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

namespace {

using namespace std::chrono_literals;

[[nodiscard]] std::optional<core::TimeRange> resolved_at(
    const core::QueryRange& asked, core::Time now) {
  const auto range = core::range_at(asked, now);
  return range ? std::optional{*range} : std::nullopt;
}

[[nodiscard]] MemberRowKind row_kind_of(const Displayed& shown,
                                        view::Measure measure) {
  if (shown.series().series.empty()) {
    return MemberRowKind::empty;
  }
  const auto drawn = view::member_series(measure, shown.shared());
  if (not drawn) {
    return MemberRowKind::sits_out;
  }
  return (*drawn)->plot().times().empty() ? MemberRowKind::empty
                                          : MemberRowKind::ready;
}

/// The series of `ready` and what they were derived from.
[[nodiscard]] DerivedSeries series_at_hand(const Ready& ready) {
  return DerivedSeries{.of = {.source = ready.arrival.raw,
                              .inputs = derivation_inputs(ready.inputs)},
                       .series = ready.shown->shared()};
}

}  // namespace

MemberRowKind row_kind(const MemberState& state, view::Measure measure) {
  return std::visit(
      core::Overloaded{
          [](const Loading&) { return MemberRowKind::loading; },
          [measure](const Ready& ready) {
            return row_kind_of(*ready.shown, measure);
          },
          [](const Unlisted&) { return MemberRowKind::unlisted; },
          [](const NotOffered&) { return MemberRowKind::not_offered; },
          [](const InMemory&) { return MemberRowKind::in_memory; },
          [](const Failed& failed) {
            return std::holds_alternative<fetch::NoData>(failed.failure.error)
                       ? MemberRowKind::empty
                       : MemberRowKind::failed;
          },
          [](const Stalled&) { return MemberRowKind::stalled; },
          [](const Cancelled&) { return MemberRowKind::cancelled; }},
      state);
}

CompareFetch::CompareFetch(CompareFetchSources sources,
                           FetchProviders providers, const Clock& clock,
                           TimerSource& timers, QObject* parent)
    : QObject{parent},
      set_{&sources.set},
      query_{&sources.query},
      display_{&sources.display},
      details_{&sources.details},
      providers_{providers},
      clock_{&clock},
      timers_{&timers},
      turn_timer_{timers.make_timer([this] { run_turn(); })},
      settle_timer_{timers.make_timer([this] { resolve_range(); })} {
  QObject::connect(set_, &CompareSet::added, this, &CompareFetch::on_added);
  QObject::connect(set_, &CompareSet::removed, this,
                   [this](const Member& member) { on_removed(member.id); });
  QObject::connect(set_, &CompareSet::choiceChanged, this,
                   &CompareFetch::on_choice_changed);
  QObject::connect(display_, &DisplaySetting::changed, this,
                   &CompareFetch::on_display_changed);
  for (const auto& member : set_->members()) {
    if (member) {
      on_added(*member);
    }
  }
}

CompareFetch::~CompareFetch() = default;

const MemberState* CompareFetch::state(MemberId id) const {
  if (const auto it = entries_.find(id); it != entries_.end()) {
    return &it->second.state;
  }
  // The set is telling of it, and this object has not heard yet.
  static const MemberState joining = Loading{};
  return set_->find(id) != nullptr ? &joining : nullptr;
}

// ---- What the set tells: noted here, acted on in the next turn ----

void CompareFetch::on_added(const Member& member) {
  const MemberId id = member.id;
  auto* const fetch = new StationFetch{
      providers_,
      [this, id](const core::StationId<core::provider::Usgs>& station,
                 core::usgs::SiteSeries series, core::Time now) {
        return adopt(id, station, std::move(series), now);
      },
      *clock_, *timers_, this};
  entries_.emplace(id, Entry{.fetch = fetch});
  QObject::connect(
      fetch, &StationFetch::progressed, this,
      [this, id](FetchGeneration, FetchStep step, fetch::Progress progress) {
        set_state(id, Loading{.step = step, .progress = progress});
      });
  QObject::connect(fetch, &StationFetch::outcome, this,
                   [this, id](FetchGeneration, const FetchOutcome& outcome) {
                     on_outcome(id, outcome);
                   });
  turn_timer_->start(0ms);
}

void CompareFetch::on_removed(MemberId id) {
  auto left = entries_.extract(id);
  if (left.empty()) {
    return;
  }
  // The set may be told to remove it from inside this fetch's own signal.
  left.mapped().fetch->stop();
  left.mapped().fetch->deleteLater();
  drop_on_pool(std::pair{std::move(left.mapped().state),
                         std::move(left.mapped().display_due)});
  if (entries_.empty()) {
    range_.reset();
    turn_timer_->stop();
    settle_timer_->stop();
  }
}

void CompareFetch::on_choice_changed(MemberId id) {
  if (Entry* const changed = entry(id)) {
    changed->choice_due = true;
    turn_timer_->start(0ms);
  }
}

// ---- What the user asks ----

void CompareFetch::set_range(const core::QueryRange& range) {
  if (entries_.empty()) {
    return;
  }
  if (range_) {
    range_->asked = range;
  } else {
    range_ = CompareRange{.asked = range, .resolved = std::nullopt};
  }
  settle_timer_->start(range_settle);
  Q_EMIT rangeChanged();
}

void CompareFetch::refresh() { resolve_range(); }

void CompareFetch::retry(MemberId id) { put_off_start(id); }

void CompareFetch::cancel(MemberId id) {
  Entry* const member = entry(id);
  if (member == nullptr) {
    return;
  }
  if (member->start_due) {  // nothing sent yet
    member->start_due = false;
    set_state(id, Cancelled{});
    return;
  }
  member->fetch->cancel();
}

// ---- The range and the starts ----

void CompareFetch::resolve_range() {
  if (not range_) {
    return;
  }
  settle_timer_->stop();
  turn_timer_->start(0ms);  // for what waited for the range to settle
  const std::optional<core::TimeRange> resolved =
      resolved_at(range_->asked, clock_->now());
  if (resolved and resolved == range_->resolved) {
    return;
  }
  range_->resolved = resolved;
  const std::vector<MemberId> members = ids();
  Q_EMIT rangeChanged();
  for (const MemberId id : members) {
    put_off_start(id);
  }
}

CompareRange CompareFetch::first_range() const {
  const core::QueryRange& asked = query_->request().range;
  if (const auto* const shown = std::get_if<Ready>(&details_->state());
      shown != nullptr and shown->arrival.requested and
      shown->arrival.request.range == asked) {
    const core::TimeRange& range = *shown->arrival.requested;
    const bool seeds =
        std::ranges::any_of(set_->members(), [&](const auto& member) {
          return member and seed_for(member->choice, range) != nullptr;
        });
    if (seeds) {
      return {.asked = asked, .resolved = range};
    }
  }
  return {.asked = asked, .resolved = resolved_at(asked, clock_->now())};
}

void CompareFetch::run_turn() {
  if (entries_.empty() or settle_timer_->active()) {
    return;  // the range settling has a turn of its own
  }
  if (not range_) {
    range_ = first_range();
    Q_EMIT rangeChanged();
  }
  for (const MemberId id : ids()) {
    if (Entry* const member = entry(id);
        member != nullptr and std::exchange(member->choice_due, false) and
        not member->start_due and asks_anew(id)) {
      put_off_start(id);
    }
    if (const Entry* const member = entry(id);
        member != nullptr and member->start_due) {
      start(id);
    }
  }
}

void CompareFetch::put_off_start(MemberId id) {
  Entry* const member = entry(id);
  if (member == nullptr) {
    return;
  }
  member->fetch->stop();
  drop_displays(*member);
  member->seeded.reset();
  member->start_due = true;
  turn_timer_->start(0ms);
  set_state(id, Loading{});
}

bool CompareFetch::asks_anew(MemberId id) const {
  const Entry& member = entries_.at(id);
  const std::optional<SentRequest>& sent =
      member.seeded ? member.seeded : member.fetch->sent();
  return not sent or view::edited_request(request_state(set_->find(id)->choice),
                                          sent->now) != sent->request;
}

void CompareFetch::start(MemberId id) {
  Entry& member = *entry(id);
  member.start_due = false;
  const view::MemberChoice& choice = set_->find(id)->choice;
  if (range_ and range_->resolved) {
    if (const Ready* const seed = seed_for(choice, *range_->resolved)) {
      take_seed(id, *seed);
      return;
    }
  }
  const core::Time now = clock_->now();
  member.fetch->start(view::edited_request(request_state(choice), now), now);
}

view::RequestState CompareFetch::request_state(
    const view::MemberChoice& choice) const {
  // A member that is asked has a range: run_turn sees to it.
  const CompareRange range = range_ ? *range_ : first_range();
  // Of one that does not resolve, the request says why there is none.
  return {.range = range.resolved
                       ? core::QueryRange{core::Between{*range.resolved}}
                       : range.asked,
          .station = view::station_choice(choice)};
}

view::EditedRequest CompareFetch::adopt(
    MemberId id, const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  const Member* const member = set_->adopt(id, station, std::move(series), now);
  if (member == nullptr) {  // unreachable: a member that leaves stops its fetch
    return view::NothingToFetch{};
  }
  return view::edited_request(request_state(member->choice), now);
}

void CompareFetch::on_outcome(MemberId id, const FetchOutcome& outcome) {
  std::visit(core::Overloaded{
                 [&](const Fetched& fetched) {
                   const view::MemberChoice& choice = set_->find(id)->choice;
                   display(id,
                           {.raw = SeriesSource{fetched.shared()},
                            .station = view::station_of(choice),
                            .request = request_state(choice),
                            .requested = range_->resolved,
                            .fetched = clock_->now()},
                           std::nullopt);
                 },
                 [&](const Idle&) {  // unreachable: a member names a station
                   qWarning("CompareFetch: a member asked for nothing");
                   set_state(id,
                             Failed{.failure = {.error = fetch::TaskFailed{},
                                                .unit = std::nullopt}});
                 },
                 [&](const auto& shown_as_is) { set_state(id, shown_as_is); }},
             outcome);
}

// ---- The seed ----

const Ready* CompareFetch::seed_for(const view::MemberChoice& choice,
                                    const core::TimeRange& range) const {
  const auto* const shown = std::get_if<Ready>(&details_->state());
  if (shown == nullptr or shown->arrival.requested != range) {
    return nullptr;
  }
  // Both over the same instants, whatever names them.
  const core::Time now = clock_->now();
  const auto request_of = [&](const view::StationChoice& station) {
    return view::edited_request(
        {.range = core::Between{range}, .station = station}, now);
  };
  const view::EditedRequest request = request_of(view::station_choice(choice));
  const bool same = std::holds_alternative<core::ProviderRequest>(request) and
                    request == request_of(shown->arrival.request.station);
  return same ? shown : nullptr;
}

void CompareFetch::take_seed(MemberId id, const Ready& seed) {
  const view::RequestState request = request_state(set_->find(id)->choice);
  const core::Time now = clock_->now();
  entry(id)->seeded =
      SentRequest{.request = view::edited_request(request, now), .now = now};
  Arrival arrival = seed.arrival;
  arrival.request = request;
  if (seed.inputs == inputs_of(id)) {
    set_state(id, Ready{.shown = seed.shown,
                        .arrival = std::move(arrival),
                        .inputs = seed.inputs});
    return;
  }
  display(id, std::move(arrival), series_at_hand(seed));
}

// ---- The displays ----

DisplayInputs CompareFetch::inputs_of(MemberId id) const {
  return display_inputs(display_->choice(),
                        view::station_choice(set_->find(id)->choice));
}

void CompareFetch::on_display_changed() {
  for (const MemberId id : ids()) {
    Entry* const member = entry(id);
    const auto* const ready =
        member != nullptr ? std::get_if<Ready>(&member->state) : nullptr;
    if (ready == nullptr) {
      continue;  // a display to come reads the inputs then
    }
    if (ready->inputs == inputs_of(id)) {
      drop_displays(*member);  // changed back
      continue;
    }
    display(id, ready->arrival, series_at_hand(*ready));
  }
}

void CompareFetch::drop_displays(Entry& entry) {
  ++entry.display_key;
  entry.under_way.reset();
  entry.display_due.reset();
}

void CompareFetch::display(MemberId id, Arrival arrival,
                           std::optional<DerivedSeries> held) {
  Entry& member = *entry(id);
  const Derivation wanted{.source = arrival.raw,
                          .inputs = derivation_inputs(inputs_of(id))};
  if (std::holds_alternative<AwaitSeries>(
          series_plan(wanted, held, member.under_way))) {
    return;  // its landing sees the new zone
  }
  drop_displays(member);
  member.display_due =
      DisplayDue{.arrival = std::move(arrival), .held = std::move(held)};
  pump_displays();
}

void CompareFetch::pump_displays() {
  while (displays_running_ < max_displays and make_next_display()) {
  }
}

bool CompareFetch::make_next_display() {
  for (const MemberId id : ids()) {
    Entry* const member = entry(id);
    if (member == nullptr or not member->display_due) {
      continue;
    }
    DisplayDue due = std::move(*member->display_due);
    member->display_due.reset();
    make_display(id, std::move(due));  // it can land inside the call
    return true;
  }
  return false;
}

void CompareFetch::make_display(MemberId id, DisplayDue due) {
  Entry& member = *entry(id);
  const DisplayInputs inputs = inputs_of(id);
  const Derivation wanted{.source = due.arrival.raw,
                          .inputs = derivation_inputs(inputs)};
  member.under_way = wanted;
  const std::uint64_t key = member.display_key;
  ++displays_running_;
  // Nothing may follow the then(): it can run inside the call.
  display_on_pool(wanted, series_plan(wanted, due.held, std::nullopt),
                  {.owner = due.arrival.station,
                   .requested = due.arrival.requested,
                   .zone = display_->time_zone()})
      .then(this, [this, id, key, arrival = std::move(due.arrival),
                   inputs](QFuture<DisplayResult> f) mutable {
        on_displayed(id, key, std::move(arrival), inputs,
                     providers::take_finished(f));
      });
}

void CompareFetch::on_displayed(MemberId id, std::uint64_t key, Arrival arrival,
                                const DisplayInputs& inputs,
                                DisplayResult shown) {
  --displays_running_;
  Entry* const member = entry(id);
  if (member == nullptr or member->display_key != key) {  // superseded
    drop_on_pool(std::pair{std::move(arrival), std::move(shown)});
    pump_displays();
    return;
  }
  member->under_way.reset();
  if (not shown) {
    set_state(id, Failed{.failure = {.error = fetch::error_of(shown.error()),
                                     .unit = std::nullopt}});
  } else {
    Ready ready{.shown = std::make_shared<const Displayed>(*std::move(shown)),
                .arrival = std::move(arrival),
                .inputs = inputs};
    if (inputs == inputs_of(id)) {
      set_state(id, std::move(ready));
    } else {  // the units or the zone changed while it was made
      display(id, ready.arrival, series_at_hand(ready));
      drop_on_pool(std::move(ready));
    }
  }
  pump_displays();
}

// ---- The entries ----

std::vector<MemberId> CompareFetch::ids() const {
  std::vector<MemberId> out;
  out.reserve(view::CompareSlot::count);
  for (const auto& member : set_->members()) {
    if (member) {
      out.push_back(member->id);
    }
  }
  return out;
}

CompareFetch::Entry* CompareFetch::entry(MemberId id) {
  const auto it = entries_.find(id);
  return it != entries_.end() ? &it->second : nullptr;
}

void CompareFetch::set_state(MemberId id, MemberState state) {
  Entry* const member = entry(id);
  if (member == nullptr) {
    return;
  }
  MemberState old = std::exchange(member->state, std::move(state));
  if (std::holds_alternative<Ready>(old)) {
    drop_on_pool(std::move(old));
  }
  Q_EMIT stateChanged(id);
}

}  // namespace mov::app
