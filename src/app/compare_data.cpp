// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_data.hpp"

#include <QFuture>
#include <QObject>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

using namespace std::chrono_literals;

[[nodiscard]] MemberStanding drawn_or_why(
    const Displayed& shown, view::SeriesMeasure measure,
    const std::optional<core::TimeRange>& range) {
  if (shown.series().series.empty()) {
    return NoValues{};
  }
  auto drawn = view::member_series(measure, shown.shared());
  if (not drawn) {
    return std::move(drawn).error();
  }
  return drawn_in(*std::move(drawn), range);
}

/// The series of `ready` and what they were derived from.
[[nodiscard]] DerivedSeries series_at_hand(const Ready& ready) {
  return DerivedSeries{.of = {.source = source_of(ready.arrival),
                              .inputs = derivation_inputs(ready.inputs)},
                       .series = ready.shown->shared()};
}

/// Whether both say the same; two Ready never do, each being a display of its
/// own.
[[nodiscard]] bool same_state(const MemberState& a, const MemberState& b) {
  return std::visit(
      [&b]<class S>(const S& state) {
        if constexpr (std::is_same_v<S, Ready>) {
          return false;
        } else {
          const auto* const other = std::get_if<S>(&b);
          return other != nullptr and *other == state;
        }
      },
      a);
}

/// The data that `state`, Details' or a member's, displays, when a fetch
/// brought them; else null.
template <class... States>
[[nodiscard]] const FetchedArrival* fetched_in(
    const std::variant<States...>& state) {
  const auto* const ready = std::get_if<Ready>(&state);
  return ready != nullptr ? std::get_if<FetchedArrival>(&ready->arrival)
                          : nullptr;
}

/// Whether `arrival`'s range went on after it was fetched: more of its data
/// have come since.
[[nodiscard]] bool reached_past(const FetchedArrival& arrival) {
  return arrival.requested.end() > arrival.fetched;
}

/// What `member` asks over `range`, as it was asked for.
[[nodiscard]] view::Question question_of(const Member& member,
                                         const core::QueryRange& range) {
  return {.range = range, .choice = view::saved_choice(member.choice)};
}

/// For what cannot happen, should it.
[[nodiscard]] Failed task_failed() {
  return {.failure = {.error = fetch::TaskFailed{}, .unit = std::nullopt}};
}

/// The one of `entries`, CompareData's, that is member `id`'s. It must be
/// there, in every build: what comes after would write to no object.
template <class Entries>
[[nodiscard]] auto& entry_in(Entries& entries, MemberId id) {
  const auto it = entries.find(id);
  if (it == entries.end()) {
    qFatal("CompareData: no entry of member %llu",
           static_cast<unsigned long long>(id.value()));
  }
  return it->second;
}

}  // namespace

std::optional<Unanswered> unanswered(const MemberState& state) {
  return std::visit(
      []<class S>(const S& ended) -> std::optional<Unanswered> {
        if constexpr (std::is_constructible_v<Unanswered, const S&>) {
          return ended;
        } else {
          return std::nullopt;
        }
      },
      state);
}

bool can_cancel(const MemberState& state) {
  return std::holds_alternative<Waiting>(state) or
         std::holds_alternative<Fetching>(state) or
         std::holds_alternative<Displaying>(state);
}

MemberStanding drawn_in(std::shared_ptr<const view::ShownSeries> series,
                        const std::optional<core::TimeRange>& range) {
  const view::PlotSeries& plot = series->plot();
  const std::optional<core::TimeRange> values = view::values_span(plot);
  if (not values) {
    return NoValues{};
  }
  if (range and not view::visible_range(plot, *range)) {
    return Elsewhere{.values = *values};
  }
  return Drawn{.series = std::move(series)};
}

MemberStanding standing(const MemberState& state, view::SeriesMeasure measure,
                        const std::optional<core::TimeRange>& range) {
  return std::visit(
      core::Overloaded{
          [&](const Ready& ready) {
            return drawn_or_why(*ready.shown, measure, range);
          },
          [](const Failed& failed) -> MemberStanding {
            if (std::holds_alternative<fetch::NoData>(failed.failure.error)) {
              return NoValues{};
            }
            return failed;
          },
          [](const auto& shown_as_is) -> MemberStanding {
            return shown_as_is;
          }},
      state);
}

const core::QueryRange& asked_of(const CompareRange& range) {
  return std::visit(
      [](const auto& r) -> const core::QueryRange& { return r.asked; }, range);
}

std::optional<core::TimeRange> instants_of(const CompareRange& range) {
  return std::visit(
      core::Overloaded{[](const SettlingRange& r) { return r.shown; },
                       [](const SettledRange& r) {
                         return r.at ? std::optional{*r.at} : std::nullopt;
                       }},
      range);
}

CompareData::CompareData(CompareDataSources sources, FetchProviders providers,
                         const Clock& clock, TimerSource& timers,
                         QObject* parent)
    : QObject{parent},
      set_{&sources.set},
      query_{&sources.query},
      display_{&sources.display},
      details_{&sources.details},
      projects_{&sources.projects},
      saved_{&sources.saved},
      providers_{providers},
      clock_{&clock},
      timers_{&timers},
      turn_timer_{timers.make_timer([this] { run_turn(); })},
      settle_timer_{timers.make_timer([this] { settle(); })} {
  QObject::connect(set_, &CompareSet::added, this, &CompareData::on_added);
  QObject::connect(set_, &CompareSet::removed, this,
                   [this](const Member& member) { on_removed(member.id); });
  QObject::connect(set_, &CompareSet::choiceChanged, this,
                   &CompareData::on_choice_changed);
  QObject::connect(display_, &DisplaySetting::changed, this,
                   &CompareData::on_display_changed);
  QObject::connect(projects_, &ProjectLayerListModel::settingsChanged, this,
                   &CompareData::on_display_changed);
  // Another session's instants. What is shown stays until the set changes.
  QObject::connect(saved_, &SavedAnswers::replaced, this, [this] {
    session_range_.reset();
    past_session_.clear();
  });
  for (const auto& member : set_->members()) {
    if (member) {
      on_added(*member);
    }
  }
}

CompareData::~CompareData() = default;

const MemberState* CompareData::state(MemberId id) const {
  if (set_->find(id) == nullptr) {
    return nullptr;  // perhaps the set is telling so, and has not told here
  }
  if (const auto it = entries_.find(id); it != entries_.end()) {
    return &it->second.state;
  }
  // The set is telling of it, and this object has not heard yet.
  static const MemberState joining = Waiting{};
  return &joining;
}

std::optional<core::TimeRange> CompareData::covered() const {
  const CompareRange* const r = range();
  return r != nullptr and set_->any_fetched() ? instants_of(*r) : std::nullopt;
}

std::optional<MemberStanding> CompareData::standing_of(
    MemberId id, view::SeriesMeasure measure) const {
  const MemberState* const s = state(id);
  if (s == nullptr) {
    return std::nullopt;
  }
  return standing(*s, measure, covered());
}

const Unanswered* CompareData::not_refreshed(MemberId id) const {
  const auto it = entries_.find(id);
  const auto* const asked =
      it != entries_.end() ? std::get_if<Asked>(&it->second.question) : nullptr;
  return asked != nullptr and asked->not_refreshed ? &*asked->not_refreshed
                                                   : nullptr;
}

const OnItsWay* CompareData::refreshing(MemberId id) const {
  const auto it = entries_.find(id);
  return it != entries_.end() and it->second.refresh
             ? &it->second.refresh->progress
             : nullptr;
}

bool CompareData::takes_cancel(MemberId id) const {
  const MemberState* const s = state(id);
  return s != nullptr and (can_cancel(*s) or refreshing(id) != nullptr);
}

bool CompareData::takes_retry(MemberId id) const {
  const MemberState* const s = state(id);
  return s != nullptr and (can_retry(*s) or not_refreshed(id) != nullptr);
}

std::optional<core::TimeRange> CompareData::session_instants() const {
  const CompareRange* const now = range();
  if (now == nullptr or not session_range_ or
      asked_of(*now) != session_range_->range()) {
    return std::nullopt;
  }
  // One that settles yet has those that it will have.
  const bool theirs = settled() != nullptr
                          ? instants_of(*now) == session_range_->at()
                          : session_at(session_range_->range()).has_value();
  return theirs ? std::optional{session_range_->at()} : std::nullopt;
}

const CompareRange* CompareData::range() const {
  const bool empty = std::ranges::none_of(
      set_->members(), [](const auto& member) { return member.has_value(); });
  return range_ and not empty ? &*range_ : nullptr;
}

// ---- What the set tells: noted here, acted on in the next turn ----

void CompareData::on_added(const Member& member) {
  const MemberId id = member.id;
  saved_->lift(view::station_of(member.choice));
  // on_removed() deletes it when its member leaves, or its parent, this, does.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  auto* const fetch = new StationFetch{
      providers_,
      fetch::Priority::secondary,
      [this, id](const core::StationId<core::provider::Usgs>& station,
                 core::usgs::SiteSeries series, core::Time now) {
        return adopt(id, station, std::move(series), now);
      },
      *clock_,
      *timers_,
      this};
  entries_.emplace(id, Entry{.fetch = fetch});
  QObject::connect(fetch, &StationFetch::started, this,
                   [this, id, fetch](FetchGeneration) {
                     set_progress(id, Fetching{.progress = fetch->progress()});
                   });
  QObject::connect(fetch, &StationFetch::progressed, this,
                   [this, id](FetchGeneration, const FetchProgress& progress) {
                     set_progress(id, Fetching{.progress = progress});
                   });
  QObject::connect(fetch, &StationFetch::outcome, this,
                   [this, id](FetchGeneration, const FetchOutcome& outcome) {
                     on_outcome(id, outcome);
                   });
  turn_timer_->start(0ms);
}

void CompareData::on_removed(MemberId id) {
  auto left = entries_.extract(id);
  if (left.empty()) {
    return;
  }
  // The set may be told to remove it from inside this fetch's own signal.
  left.mapped().fetch->stop();
  left.mapped().fetch->deleteLater();
  // Often the last owner of a year of minutes, or of a removed layer's file. A
  // display under way holds its series too, until it lands in on_displayed.
  drop_on_pool(std::pair{std::move(left.mapped().state),
                         std::move(left.mapped().display)});
  if (entries_.empty()) {
    range_.reset();
    newer_range_.reset();
    turn_timer_->stop();
    settle_timer_->stop();
  }
}

void CompareData::on_choice_changed(MemberId id) {
  if (Entry* const changed = entry(id)) {
    changed->choice_due = true;
    turn_timer_->start(0ms);
  }
}

// ---- What the user asks ----

void CompareData::set_range(const core::QueryRange& range) {
  Q_ASSERT(not set_->notifying());
  if (entries_.empty()) {
    return;
  }
  std::ranges::for_each(set_->members(), [this](const auto& member) {
    if (member) {
      saved_->lift(view::station_of(member->choice));
    }
  });
  const CompareRange settling = SettlingRange{
      .asked = range, .shown = range_ ? instants_of(*range_) : std::nullopt};
  settle_timer_->start(range_settle);
  if (range_ != settling) {
    range_ = settling;
    Q_EMIT rangeChanged();
  }
}

void CompareData::restore_range(const core::ResolvedRange& range) {
  Q_ASSERT(not set_->notifying());
  if (entries_.empty()) {
    return;
  }
  session_range_ = range;
  std::erase(past_session_, range.range());
  settle_at({.asked = range.range(), .at = range.at()});
}

bool CompareData::can_refresh() const {
  return settled() != nullptr and set_->any_fetched() and
         std::ranges::none_of(entries_, [this](const auto& entry) {
           return takes_cancel(entry.first);
         });
}

void CompareData::refresh() {
  Q_ASSERT(not set_->notifying());
  if (not can_refresh()) {
    return;
  }
  set_newer_range();
  turn_timer_->start(0ms);
  const bool moves = newer_range_.has_value();
  tell(core::filter_map(ids(), [&](MemberId id) -> std::optional<Replaced> {
    Entry& member = entry_of(id);
    // A file has nothing newer.
    if (not view::is_fetched(member_of(id).choice) and
        not can_retry(member.state)) {
      return std::nullopt;
    }
    return start_again(id, member,
                       {.first = AskFirst::network, .newer_range = moves},
                       Meanwhile::what_it_has);
  }));
}

void CompareData::retry(MemberId id) {
  Q_ASSERT(not set_->notifying());
  Entry* const member = entry(id);
  if (member == nullptr or not takes_retry(id)) {
    return;
  }
  StartDue due{.first = AskFirst::network};
  if (const auto* const old = fetched_in(member->state)) {
    const SettledRange* const now = settled();
    // Nobody has newer data than it: it asks for what the refresh asked for.
    if (now != nullptr and now->at and old->requested == *now->at) {
      set_newer_range();
      due.newer_range = newer_range_.has_value();
    }
  }
  turn_timer_->start(0ms);
  tell(one(start_again(id, *member, std::move(due), Meanwhile::what_it_has)));
}

void CompareData::cancel(MemberId id) {
  Q_ASSERT(not set_->notifying());
  Entry* const member = entry(id);
  if (member == nullptr or not takes_cancel(id)) {
    return;
  }
  if (member->refresh) {
    member->fetch->stop();
    keep_older(id, Cancelled{});
    return;
  }
  const Withdrawn withdrawn{.first = first_of(member->question)};
  turn_for_saved(withdrawn.first);
  tell(one(halt(id, *member, withdrawn, Cancelled{})));
}

// ---- The range and the starts ----

void CompareData::settle() {
  if (range_) {
    settle_at(instants_now(asked_of(*range_)));
  }
}

void CompareData::set_newer_range() {
  const bool in_use = std::ranges::any_of(entries_, [this](const auto& entry) {
    return asks_newer_range(entry.second);
  });
  const SettledRange* const now = settled();
  if (in_use or now == nullptr) {
    return;
  }
  const SettledRange next{.asked = now->asked,
                          .at = core::range_at(now->asked, clock_->now())};
  newer_range_ = next != *now ? std::optional{next} : std::nullopt;
}

bool CompareData::asks_newer_range(const Entry& member) const {
  if (not newer_range_) {
    return false;
  }
  const bool on_its_way = member.refresh or can_cancel(member.state);
  return std::visit(
      core::Overloaded{[](const StartDue& due) { return due.newer_range; },
                       [&](const Asked& asked) {
                         return on_its_way and newer_range_->at and
                                asked.range == *newer_range_->at;
                       },
                       [](const Withdrawn&) { return false; }},
      member.question);
}

std::vector<CompareData::Replaced> CompareData::move_range(
    const SettledRange& next) {
  const std::optional<core::TimeRange> at = instants_of(CompareRange{next});
  auto* const settling =
      range_ ? std::get_if<SettlingRange>(&*range_) : nullptr;
  if (settling != nullptr) {
    settling->shown = at;
  } else {
    range_ = next;
  }
  turn_timer_->start(0ms);
  return core::filter_map(ids(), [&](MemberId id) -> std::optional<Replaced> {
    Entry& member = entry_of(id);
    const auto* const asked = std::get_if<Asked>(&member.question);
    // What was not refreshed stays as it is, and what has failed.
    const bool joined_before =
        asked != nullptr and view::is_fetched(member_of(id).choice) and
        asked->range != at and not asked->not_refreshed and
        not unanswered(member.state);
    return joined_before
               ? std::optional{start_again(id, member, {.first = asked->first},
                                           Meanwhile::what_it_has)}
               : std::nullopt;
  });
}

void CompareData::turn_for_saved(AskFirst ended) {
  if (ended == AskFirst::network) {
    turn_timer_->start(0ms);
  }
}

bool CompareData::is_answered_by_session() const {
  return session_range_ and
         std::ranges::any_of(set_->members(), [this](const auto& member) {
           return member and
                  saved_->find(question_of(*member, session_range_->range()),
                               session_range_->at()) != nullptr;
         });
}

std::optional<core::TimeRange> CompareData::session_at(
    const core::QueryRange& asked) const {
  const bool given = session_range_ and session_range_->range() == asked and
                     not std::ranges::contains(past_session_, asked);
  return given and is_answered_by_session()
             ? std::optional{session_range_->at()}
             : std::nullopt;
}

SettledRange CompareData::instants_now(const core::QueryRange& asked) const {
  if (const auto at = session_at(asked)) {
    return {.asked = asked, .at = *at};
  }
  return {.asked = asked, .at = core::range_at(asked, clock_->now())};
}

bool CompareData::is_saved(const Entry& member) {
  const auto* const asked = std::get_if<Asked>(&member.question);
  return asked != nullptr and asked->saved != nullptr;
}

AskFirst CompareData::first_of(const Question& question) {
  return std::visit([](const auto& q) { return q.first; }, question);
}

bool CompareData::starts_again(const Entry& member) {
  if (member.refresh) {
    return false;  // it does already
  }
  if (is_saved(member)) {
    // As SelectionFetch: more of its data may have come since it was saved.
    const view::SavedAnswerParts& kept =
        std::get<Asked>(member.question).saved->parts();
    return kept.range.at().end() > kept.fetched;
  }
  return out_of_date(member.state);
}

void CompareData::settle_at(const SettledRange& next) {
  settle_timer_->stop();
  turn_timer_->start(0ms);  // for what is halted here, and what waited
  const std::optional<core::TimeRange> before =
      range_ ? instants_of(*range_) : std::nullopt;
  const CompareRange now = next;
  const bool moved = not before or instants_of(now) != before;
  const bool changed = std::exchange(range_, now) != now;
  // A refresh under way is of another range.
  const bool off_course =
      moved or (newer_range_ and newer_range_->asked != next.asked);

  std::vector<Replaced> replaced = core::filter_map(ids(), [&](MemberId id) {
    return follow_range(id, {.moved = moved, .off_course = off_course});
  });
  if (off_course) {
    newer_range_.reset();
  }
  if (changed) {
    Q_EMIT rangeChanged();
  }
  tell(std::move(replaced));
}

std::optional<CompareData::Replaced> CompareData::follow_range(
    MemberId id, RangeChange change) {
  Entry& member = entry_of(id);
  const bool out_of_range =
      (change.moved and view::is_fetched(member_of(id).choice)) or
      (change.off_course and asks_newer_range(member));
  // The user's Cancel stays.
  if (std::holds_alternative<Withdrawn>(member.question) or
      not(out_of_range or starts_again(member))) {
    return std::nullopt;
  }
  if (change.moved) {
    return start_again(id, member, {.first = AskFirst::session},
                       Meanwhile::nothing);
  }
  const auto* const old = fetched_in(member.state);
  // Over the same instants the session would only answer as it did.
  const bool of_network = member.refresh or is_saved(member);
  return start_again(
      id, member,
      {.newer_than =
           old != nullptr ? std::optional{old->fetched} : std::nullopt,
       .first = of_network ? AskFirst::network : AskFirst::session},
      Meanwhile::what_it_has);
}

bool CompareData::out_of_date(const MemberState& state) {
  const auto* const old = fetched_in(state);
  return old != nullptr ? reached_past(*old) : can_retry(state);
}

SettledRange CompareData::first_range() const {
  const core::QueryRange& asked = query_->request().range;
  if (const auto saved = saved_range(asked)) {
    return {.asked = asked, .at = saved->at()};
  }
  const core::Time now = clock_->now();
  if (const auto* const shown = fetched_in(details_->state());
      shown != nullptr and shown->request.range == asked) {
    const core::TimeRange& range = shown->requested;
    const bool moves_on = std::holds_alternative<core::Latest>(asked);
    const bool seeds =
        not(moves_on and now - range.end() >= seed_age) and
        std::ranges::any_of(set_->members(), [&](const auto& member) {
          return member and
                 seed_for(member->choice, range, std::nullopt) != nullptr;
        });
    if (seeds) {
      return {.asked = asked, .at = range};
    }
  }
  return {.asked = asked, .at = core::range_at(asked, now)};
}

std::optional<core::ResolvedRange> CompareData::saved_range(
    const core::QueryRange& asked) const {
  if (std::ranges::contains(past_session_, asked)) {
    return std::nullopt;
  }
  const auto answers = core::filter_map(
      set_->members(), [&](const std::optional<Member>& member) {
        const SharedAnswer answer =
            member ? saved_->find(question_of(*member, asked)) : nullptr;
        return answer != nullptr ? std::optional{answer->parts().range}
                                 : std::nullopt;
      });
  return answers.empty() ? std::nullopt : std::optional{answers.front()};
}

const SettledRange* CompareData::settled() const {
  return range_ ? std::get_if<SettledRange>(&*range_) : nullptr;
}

void CompareData::run_turn() {
  if (entries_.empty()) {
    return;
  }
  if (not range_) {
    const SettledRange first = first_range();
    range_ = first;
    if (const auto saved = saved_range(first.asked)) {
      session_range_ = saved;
    }
    Q_EMIT rangeChanged();
  }
  // Every telling below may lead to another range or another set: what is left
  // to do then has a turn of its own.
  const SettledRange* const over = settled();
  if (over == nullptr) {
    return;
  }
  const SettledRange range_now = *over;
  tell(core::filter_map(
      ids(), [&](MemberId id) { return start_in_turn(id, range_now); }));
  for (const MemberId id : ids()) {
    const SettledRange* const range = settled();
    if (range == nullptr) {
      return;
    }
    const Entry* const member = entry(id);
    if (member != nullptr and
        std::holds_alternative<StartDue>(member->question)) {
      start(id, *range);
    }
  }
}

std::optional<CompareData::Replaced> CompareData::start_in_turn(
    MemberId id, const SettledRange& range) {
  Entry* const member = entry(id);
  if (member == nullptr) {
    return std::nullopt;
  }
  if (std::exchange(member->choice_due, false)) {
    if (auto followed = follow_choice(id, *member, range)) {
      return followed;
    }
  }
  auto ended = unanswered(member->state);
  if (ended and first_of(member->question) == AskFirst::network and
      answer_for(id, range) != nullptr) {
    return halt(id, *member, StartDue{.not_refreshed = std::move(ended)},
                Waiting{});
  }
  return std::nullopt;
}

std::optional<CompareData::Replaced> CompareData::follow_choice(
    MemberId id, Entry& member, const SettledRange& range) {
  const Member& chosen = member_of(id);
  if (member.refresh) {
    const view::Question& shown = member.refresh->before.question;
    if (question_of(chosen, shown.range) != shown) {
      return halt(id, member, StartDue{}, Waiting{});
    }
  }
  if (not asks_anew(id)) {
    return std::nullopt;
  }
  // A catalog that lands while the network is asked makes the request another
  // one; what the user wants to know is the same.
  const auto& asked = std::get<Asked>(member.question);
  if (question_of(chosen, range.asked) != asked.question) {
    return halt(id, member, StartDue{}, Waiting{});
  }
  return start_again(
      id, member,
      {.first = asked.first, .newer_range = asks_newer_range(member)},
      Meanwhile::what_it_has);
}

bool CompareData::asks_anew(MemberId id) const {
  const auto* const asked = std::get_if<Asked>(&entry_of(id).question);
  if (asked == nullptr) {
    return false;  // it starts anyway, or the user withdrew it
  }
  if (asked->saved != nullptr) {
    return question_of(member_of(id), asked->question.range) != asked->question;
  }
  const view::RequestState now{
      .range = asked->state.range,
      .station = view::station_choice(member_of(id).choice)};
  return view::edited_request(now, asked->sent.now) != asked->sent.request;
}

void CompareData::start(MemberId id, const SettledRange& of_set) {
  Entry& member = entry_of(id);
  StartDue due = std::get<StartDue>(member.question);
  const SettledRange range =
      due.newer_range and newer_range_ ? *newer_range_ : of_set;
  const SharedAnswer saved =
      due.first == AskFirst::session ? answer_for(id, range) : nullptr;
  const view::MemberChoice& choice = member_of(id).choice;
  // Of a range that fits no Time, the request says why there is none.
  view::RequestState state{
      .range =
          range.at ? core::QueryRange{core::Between{*range.at}} : range.asked,
      .station = view::station_choice(choice)};
  const core::Time now = clock_->now();
  SentRequest sent{.request = view::edited_request(state, now), .now = now};
  member.question =
      Asked{.state = std::move(state),
            .range = range.at ? std::optional{*range.at} : std::nullopt,
            .sent = sent,
            .question = question_of(member_of(id), range.asked),
            .first = due.first,
            .saved = saved,
            .not_refreshed =
                saved != nullptr ? std::move(due.not_refreshed) : std::nullopt};
  if (saved != nullptr) {
    take_saved(id, saved);
    return;
  }
  if (range.at and due.first == AskFirst::session) {
    if (const Ready* const seed = seed_for(choice, *range.at, due.newer_than)) {
      take_seed(id, *seed);
      return;
    }
  }
  RequestBudget* const budget =
      due.first == AskFirst::session
          ? saved_->budget_for(std::get<Asked>(member.question).question)
          : nullptr;
  member.fetch->start(std::move(sent.request), now, cache_use(due.first),
                      budget);
}

view::EditedRequest CompareData::adopt(
    MemberId id, const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries series, core::Time now) {
  const Member* const member = set_->adopt(id, station, std::move(series), now);
  Entry* const adopting = entry(id);
  auto* const asked =
      adopting != nullptr ? std::get_if<Asked>(&adopting->question) : nullptr;
  if (member == nullptr or asked == nullptr) {
    // Unreachable: a member that leaves or is halted stops its fetch.
    return view::NothingToFetch{};
  }
  asked->state.station = view::station_choice(member->choice);
  asked->sent = SentRequest{.request = view::edited_request(asked->state, now),
                            .now = now};
  // Only now is it known what is asked.
  asked->question = question_of(*member, asked->question.range);
  if (asked->range and asked->first == AskFirst::session) {
    if (const SharedAnswer saved =
            saved_->find(asked->question, *asked->range)) {
      asked->saved = saved;
      adopting->fetch->stop();
      take_saved(id, saved);
      return view::NothingToFetch{};  // its fetch is stopped: nobody reads it
    }
  }
  return asked->sent.request;
}

SharedAnswer CompareData::answer_for(MemberId id, const SettledRange& range) {
  if (not range.at) {
    return nullptr;
  }
  const Member* member = &member_of(id);
  if (const auto* const site = saved_->series_for(member->choice)) {
    member = set_->adopt(id, core::StationId{site->station}, site->site,
                         clock_->now());
  }
  return member != nullptr
             ? saved_->find(question_of(*member, range.asked), *range.at)
             : nullptr;
}

const Ready* CompareData::shown_of(const SeriesSource& source) const {
  const auto* const shown = std::get_if<Ready>(&details_->state());
  return shown != nullptr and source_of(shown->arrival) == source ? shown
                                                                  : nullptr;
}

void CompareData::take_saved(MemberId id, const SharedAnswer& saved) {
  if (const Ready* const shown = shown_of(SeriesSource{saved})) {
    take_seed(id, *shown);
    return;
  }
  to_display(id,
             saved_arrival(saved, view::station_of(member_of(id).choice),
                           std::get<Asked>(entry_of(id).question).state),
             std::nullopt);
}

void CompareData::on_outcome(MemberId id, const FetchOutcome& outcome) {
  std::visit(
      core::Overloaded{
          [&](const Fetched& fetched) { on_fetched(id, fetched); },
          [&](const InMemory& memory) { show_project(id, memory.station); },
          [&](const Idle&) {  // unreachable: a member names a station
            qWarning("CompareData: a member asked for nothing");
            end(id, task_failed());
          },
          [&](const auto& ended) { end(id, ended); }},
      outcome);
}

void CompareData::on_fetched(MemberId id, const Fetched& fetched) {
  const auto* const asked = std::get_if<Asked>(&entry_of(id).question);
  if (asked == nullptr or not asked->range) {
    return;  // unreachable: a halted fetch and one over no range do not land
  }
  on_newer(id);
  // What was asked, whatever the choice has become since.
  to_display(id,
             FetchedArrival{.raw = fetched.shared(),
                            .station = view::station_of(member_of(id).choice),
                            .asked = asked->question.range,
                            .request = asked->state,
                            .requested = *asked->range,
                            .fetched = fetched.arrived()},
             std::nullopt);
}

void CompareData::on_newer(MemberId id) {
  const auto& asked = std::get<Asked>(entry_of(id).question);
  if (not asked.range) {
    return;
  }
  const core::QueryRange& range = asked.question.range;
  const bool of_session = session_range_ and session_range_->range() == range;
  // Whoever's data they are, and whatever brought them.
  if (std::holds_alternative<core::Latest>(range) and
      not(of_session and session_range_->at() == *asked.range)) {
    if (not std::ranges::contains(past_session_, range)) {
      past_session_.push_back(range);
    }
  }
  saved_->newer_came(asked.question, *asked.range);
}

void CompareData::show_project(MemberId id,
                               const view::ProjectStationRef& station) {
  if (not std::holds_alternative<Asked>(entry_of(id).question)) {
    return;  // unreachable: a halted fetch has no outcome
  }
  std::optional<ProjectSeries> raw = series_of(*projects_, station);
  if (not raw) {
    // Unreachable: AppState has CompareSet::forget_layer follow
    // ProjectLayerListModel::removed, so a layer's members leave with it.
    qWarning("CompareData: a member of no layer");
    end(id, task_failed());
    return;
  }
  if (const Ready* const shown = shown_of(SeriesSource{*raw})) {
    take_seed(id, *shown);
    return;
  }
  to_display(id, ProjectArrival{.raw = *std::move(raw), .station = station},
             std::nullopt);
}

// ---- The seed ----

const Ready* CompareData::seed_for(const view::MemberChoice& choice,
                                   const core::TimeRange& range,
                                   std::optional<core::Time> newer_than) const {
  const FetchedArrival* const shown = fetched_in(details_->state());
  // A saved answer is given by its question alone (answer_for).
  if (shown == nullptr or saved_in(*shown) != nullptr or
      shown->requested != range) {
    return nullptr;
  }
  const core::Time now = clock_->now();
  const bool stale = reached_past(*shown) and now - shown->fetched >= seed_age;
  if (stale or (newer_than and shown->fetched <= *newer_than)) {
    return nullptr;
  }
  // Both over the same instants, whatever names them.
  const auto request_of = [&](const view::StationChoice& station) {
    return view::edited_request(
        {.range = core::Between{range}, .station = station}, now);
  };
  const view::EditedRequest request = request_of(view::station_choice(choice));
  const bool same = std::holds_alternative<core::ProviderRequest>(request) and
                    request == request_of(shown->request.station);
  return same ? std::get_if<Ready>(&details_->state()) : nullptr;
}

void CompareData::take_seed(MemberId id, const Ready& seed) {
  Arrival arrival = seed.arrival;
  auto* const fetched = std::get_if<FetchedArrival>(&arrival);
  const auto* const asked = std::get_if<Asked>(&entry_of(id).question);
  if (fetched != nullptr and asked != nullptr) {
    fetched->asked = asked->question.range;
    fetched->request = asked->state;
    if (saved_in(*fetched) == nullptr) {
      on_newer(id);
    }
  }
  if (seed.inputs == inputs_of(id)) {
    land(id, Ready{.shown = seed.shown,
                   .arrival = std::move(arrival),
                   .inputs = seed.inputs});
    return;
  }
  to_display(id, std::move(arrival), series_at_hand(seed));
}

// ---- The displays ----

bool CompareData::is_current(MemberId id, const Ready& ready) const {
  return ready.inputs == inputs_of(id) and
         source_of(ready.arrival) ==
             source_of(up_to_date(ready.arrival, *projects_));
}

DisplayInputs CompareData::inputs_of(MemberId id) const {
  return display_inputs(display_->choice(),
                        view::station_choice(member_of(id).choice));
}

void CompareData::on_display_changed() {
  for (const MemberId id : ids()) {
    Entry* const member = entry(id);
    const auto* const ready =
        member != nullptr ? std::get_if<Ready>(&member->state) : nullptr;
    if (ready == nullptr) {
      continue;  // a display to come reads the inputs then
    }
    if (member->refresh and
        std::holds_alternative<Displaying>(member->refresh->progress)) {
      continue;  // so does that of the newer data
    }
    if (is_current(id, *ready)) {  // changed back
      drop(take_display(*member));
      continue;
    }
    put_due(id, *member, ready->arrival, series_at_hand(*ready));
  }
  pump_displays();
}

void CompareData::to_display(MemberId id, Arrival arrival,
                             std::optional<DerivedSeries> held) {
  Entry& member = entry_of(id);
  put_due(id, member, std::move(arrival), std::move(held));
  set_progress(id, Displaying{});
  pump_displays();
}

CompareData::Display CompareData::take_display(Entry& entry) {
  ++entry.display_key;
  return std::exchange(entry.display, std::monostate{});
}

void CompareData::drop(Display display) {
  if (std::holds_alternative<DisplayDue>(display)) {
    drop_on_pool(std::move(display));
  }
}

void CompareData::put_due(MemberId id, Entry& entry, Arrival arrival,
                          std::optional<DerivedSeries> held) const {
  arrival = up_to_date(std::move(arrival), *projects_);
  const Derivation wanted{.source = source_of(arrival),
                          .inputs = derivation_inputs(inputs_of(id))};
  const auto* const under_way = std::get_if<Derivation>(&entry.display);
  if (not series_plan(
          wanted, held,
          under_way != nullptr ? std::optional{*under_way} : std::nullopt)) {
    return;  // the landing of the one under way sees the new zone
  }
  drop(take_display(entry));
  entry.display =
      DisplayDue{.arrival = std::move(arrival), .held = std::move(held)};
}

void CompareData::pump_displays() {
  while (displays_running_ < max_displays and make_next_display()) {
  }
}

bool CompareData::make_next_display() {
  const std::vector<MemberId> all = ids();
  const auto next = std::ranges::find_if(all, [this](MemberId id) {
    const Entry* const member = entry(id);
    return member != nullptr and
           std::holds_alternative<DisplayDue>(member->display);
  });
  if (next == all.end()) {
    return false;
  }
  Entry& member = entry_of(*next);
  // It can land inside the call.
  make_display(*next, member, std::get<DisplayDue>(std::move(member.display)));
  return true;
}

void CompareData::make_display(MemberId id, Entry& entry, DisplayDue due) {
  const DisplayInputs inputs = inputs_of(id);
  due.arrival = up_to_date(std::move(due.arrival), *projects_);
  const Derivation wanted{.source = source_of(due.arrival),
                          .inputs = derivation_inputs(inputs)};
  entry.display = wanted;
  const std::uint64_t key = entry.display_key;
  ++displays_running_;
  SeriesFrom from =
      series_plan(wanted, due.held, std::nullopt).value_or(wanted);
  if (due.held) {
    drop_on_pool(std::move(due.held));
  }
  const DisplayContext context{.owner = station_of(due.arrival),
                               .requested = requested_of(due.arrival),
                               .zone = display_->time_zone(),
                               .now = clock_->now()};
  // Nothing may follow the then(): it can run inside the call.
  display_on_pool(std::move(from), context)
      .then(this, [this, id, key, arrival = std::move(due.arrival),
                   inputs](QFuture<DisplayResult> f) mutable {
        on_displayed(id, key, std::move(arrival), inputs,
                     providers::take_finished(f));
      });
}

void CompareData::on_displayed(MemberId id, std::uint64_t key, Arrival arrival,
                               const DisplayInputs& inputs,
                               DisplayResult shown) {
  --displays_running_;
  Entry* const member = entry(id);
  if (member == nullptr or member->display_key != key) {  // superseded
    drop_on_pool(std::pair{std::move(arrival), std::move(shown)});
    pump_displays();
    return;
  }
  member->display = std::monostate{};
  // Of the data that wait for newer ones.
  const bool older = member->refresh and not std::holds_alternative<Displaying>(
                                             member->refresh->progress);
  if (not shown) {
    if (not older) {
      end(id, Failed{.failure = {.error = fetch::error_of(shown.error()),
                                 .unit = std::nullopt}});
    }
  } else {
    Ready ready{.shown = std::make_shared<const Displayed>(*std::move(shown)),
                .arrival = std::move(arrival),
                .inputs = inputs};
    if (is_current(id, ready)) {
      if (older) {
        set_state(id, std::move(ready));
      } else {
        land(id, std::move(ready));
      }
    } else {  // the units, the zone or the layer's settings changed meanwhile
      put_due(id, *member, ready.arrival, series_at_hand(ready));
      drop_on_pool(std::move(ready));
    }
  }
  pump_displays();
}

// ---- The entries ----

std::vector<MemberId> CompareData::ids() const {
  return core::filter_map(set_->members(), [](const auto& member) {
    return member.transform([](const Member& m) { return m.id; });
  });
}

CompareData::Entry* CompareData::entry(MemberId id) {
  const auto it = entries_.find(id);
  return it != entries_.end() ? &it->second : nullptr;
}

CompareData::Entry& CompareData::entry_of(MemberId id) {
  return entry_in(entries_, id);
}

const CompareData::Entry& CompareData::entry_of(MemberId id) const {
  return entry_in(entries_, id);
}

const Member& CompareData::member_of(MemberId id) const {
  const Member* const member = set_->find(id);
  if (member == nullptr) {
    qFatal("CompareData: member %llu is not in the set",
           static_cast<unsigned long long>(id.value()));
  }
  return *member;
}

CompareData::Replaced CompareData::replace(MemberId id, Entry& entry,
                                           MemberState state) {
  const bool changed = not same_state(entry.state, state);
  return {.id = id,
          .state = std::exchange(entry.state, std::move(state)),
          .display = {},
          .changed = changed};
}

CompareData::Replaced CompareData::halt(MemberId id, Entry& entry,
                                        Question question, MemberState state) {
  entry.fetch->stop();
  entry.question = std::move(question);
  entry.refresh.reset();
  Replaced replaced = replace(id, entry, std::move(state));
  replaced.display = take_display(entry);
  return replaced;
}

CompareData::Replaced CompareData::start_again(MemberId id, Entry& entry,
                                               StartDue due, Meanwhile shows) {
  const auto* const asked = std::get_if<Asked>(&entry.question);
  if (shows == Meanwhile::nothing or
      not std::holds_alternative<Ready>(entry.state) or
      (not entry.refresh and asked == nullptr)) {
    return halt(id, entry, std::move(due), Waiting{});
  }
  entry.fetch->stop();
  // The display of the older data goes on, if they have one under way.
  Display given_up;
  if (entry.refresh and
      std::holds_alternative<Displaying>(entry.refresh->progress)) {
    given_up = take_display(entry);
  }
  Asked before =
      entry.refresh ? std::move(entry.refresh->before) : Asked{*asked};
  entry.refresh = Refresh{.progress = Waiting{}, .before = std::move(before)};
  entry.question = std::move(due);
  return {.id = id,
          .state = Waiting{},
          .display = std::move(given_up),
          .changed = true};
}

std::vector<CompareData::Replaced> CompareData::one(Replaced replaced) {
  std::vector<Replaced> out;
  out.push_back(std::move(replaced));
  return out;
}

void CompareData::tell(std::vector<Replaced> replaced) {
  for (const Replaced& r : replaced) {
    if (r.changed and set_->find(r.id) != nullptr) {
      Q_EMIT stateChanged(r.id);
    }
  }
  const auto holds_series = [](const Replaced& r) {
    return std::holds_alternative<Ready>(r.state) or
           std::holds_alternative<DisplayDue>(r.display);
  };
  if (std::ranges::any_of(replaced, holds_series)) {
    drop_on_pool(std::move(replaced));
  }
}

void CompareData::set_progress(MemberId id, OnItsWay progress) {
  Entry& member = entry_of(id);
  if (not member.refresh) {
    set_state(id, std::visit([](auto p) { return MemberState{p}; }, progress));
    return;
  }
  const bool changed =
      std::exchange(member.refresh->progress, progress) != progress;
  tell(one({.id = id, .state = Waiting{}, .display = {}, .changed = changed}));
}

void CompareData::end(MemberId id, const Unanswered& ended) {
  const Entry& member = entry_of(id);
  if (member.refresh) {
    keep_older(id, ended);
    return;
  }
  turn_for_saved(first_of(member.question));
  set_state(id,
            std::visit([](const auto& e) { return MemberState{e}; }, ended));
}

void CompareData::keep_older(MemberId id, const Unanswered& why) {
  Entry& member = entry_of(id);
  std::optional<Refresh> refresh = std::exchange(member.refresh, std::nullopt);
  if (not refresh) {
    return;  // unreachable: nobody calls it then
  }
  if (std::holds_alternative<Displaying>(refresh->progress)) {
    drop(take_display(member));
  }
  refresh->before.not_refreshed = why;
  member.question = std::move(refresh->before);
  const Ready& shown = std::get<Ready>(member.state);
  if (not is_current(id, shown)) {  // other units since
    put_due(id, member, shown.arrival, series_at_hand(shown));
  }
  tell(one({.id = id, .state = Waiting{}, .display = {}, .changed = true}));
  pump_displays();
}

void CompareData::land(MemberId id, Ready ready) {
  Entry& member = entry_of(id);
  const bool moves = asks_newer_range(member);
  drop(take_display(member));
  member.refresh.reset();
  std::vector<Replaced> replaced =
      one(replace(id, member, MemberState{std::move(ready)}));
  if (moves and newer_range_) {
    const SettledRange next = *newer_range_;
    newer_range_.reset();
    std::ranges::move(move_range(next), std::back_inserter(replaced));
    Q_EMIT rangeChanged();
  }
  tell(std::move(replaced));
}

void CompareData::set_state(MemberId id, MemberState state) {
  if (Entry* const member = entry(id)) {
    tell(one(replace(id, *member, std::move(state))));
  }
}

}  // namespace mov::app
