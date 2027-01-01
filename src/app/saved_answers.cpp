// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/saved_answers.hpp"

#include <QtCore/QtGlobal>
#include <algorithm>
#include <concepts>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/display_task.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// The answer of the first of `entries` that passes `wanted`; null for none.
template <std::ranges::forward_range Entries,
          std::predicate<std::ranges::range_reference_t<Entries>> Wanted>
[[nodiscard]] SharedAnswer first_answer(const Entries& entries, Wanted wanted) {
  const auto found = std::ranges::find_if(entries, wanted);
  return found != std::ranges::end(entries) ? found->answer : nullptr;
}

[[nodiscard]] bool is_of(const view::SavedAnswer& answer,
                         const view::StationRef& station) {
  return view::station_of(view::from_saved(answer.asked().choice)) == station;
}

}  // namespace

SavedAnswers::SavedAnswers(QObject* parent) : QObject{parent} {}

SavedAnswers::~SavedAnswers() = default;

void SavedAnswers::replace(std::vector<SharedAnswer> answers) {
  Q_ASSERT(not std::ranges::contains(answers, nullptr));
  std::vector<Entry> entries = core::to_vector(
      std::move(answers) | std::views::transform([](const SharedAnswer& a) {
        return Entry{.answer = a};
      }));
  std::vector<Entry> old = std::exchange(entries_, std::move(entries));
  by_file_.clear();
  budget_ = {};
  Q_EMIT replaced();
  drop_on_pool(std::move(old));  // years of minutes, perhaps
}

SharedAnswer SavedAnswers::find(const view::Question& asked) const {
  return first_answer(entries_, [&asked](const Entry& entry) {
    return entry.newer == Newer::none and entry.answer->asked() == asked;
  });
}

SharedAnswer SavedAnswers::find(const view::Question& asked,
                                const core::TimeRange& at) const {
  return first_answer(entries_, [&](const Entry& entry) {
    return entry.newer != Newer::same_instants and
           entry.answer->parts().range.at() == at and
           entry.answer->asked() == asked;
  });
}

std::vector<view::KeptAnswer> SavedAnswers::good() const {
  return core::filter_map(
      entries_, [](const Entry& entry) -> std::optional<view::KeptAnswer> {
        return entry.newer != Newer::same_instants
                   ? view::KeptAnswer::of(entry.answer)
                   : std::nullopt;
      });
}

void SavedAnswers::limit(std::vector<AskedByFile> questions) {
  by_file_ = std::move(questions);
}

void SavedAnswers::lift(const view::StationRef& station) {
  std::erase_if(by_file_, [&station](const AskedByFile& question) {
    return question.station == station;
  });
}

RequestBudget* SavedAnswers::budget_for(const view::Question& asked) {
  return budget_of({.station = view::station_of(view::from_saved(asked.choice)),
                    .range = asked.range});
}

RequestBudget* SavedAnswers::budget_for(const view::ProjectStationRef& run) {
  return budget_of({.station = run, .range = std::nullopt});
}

RequestBudget* SavedAnswers::budget_of(const AskedByFile& question) {
  return std::ranges::contains(by_file_, question) ? &budget_ : nullptr;
}

void SavedAnswers::newer_came(const view::Question& asked,
                              const core::TimeRange& at) {
  auto answered = entries_ | std::views::filter([&asked](const Entry& entry) {
                    return entry.answer->asked() == asked;
                  });
  std::ranges::for_each(answered, [&at](Entry& entry) {
    entry.newer = std::max(entry.newer, entry.answer->parts().range.at() == at
                                            ? Newer::same_instants
                                            : Newer::other_instants);
  });
}

std::optional<SavedAnswers::Place> SavedAnswers::place_of(
    const view::StationRef& station) const {
  const SharedAnswer found = first_answer(
      entries_,
      [&station](const Entry& entry) { return is_of(*entry.answer, station); });
  return found != nullptr
             ? std::optional{Place{.name = found->parts().name,
                                   .location = found->parts().location}}
             : std::nullopt;
}

std::optional<view::SavedChoice> SavedAnswers::choice_of(
    const view::StationRef& station, const core::QueryRange& range) const {
  const SharedAnswer over_range =
      first_answer(entries_, [&](const Entry& entry) {
        return entry.answer->parts().range.range() == range and
               is_of(*entry.answer, station);
      });
  const SharedAnswer found =
      over_range != nullptr
          ? over_range
          : first_answer(entries_, [&station](const Entry& entry) {
              return is_of(*entry.answer, station);
            });
  return found != nullptr ? std::optional{found->asked().choice} : std::nullopt;
}

const view::UsgsAnswer* SavedAnswers::site_of(
    const core::StationId<core::provider::Usgs>& station) const {
  const auto sites =
      entries_ | std::views::transform([](const Entry& entry) {
        return std::get_if<view::UsgsAnswer>(&entry.answer->parts().choice);
      });
  const auto found =
      std::ranges::find_if(sites, [&station](const view::UsgsAnswer* site) {
        return site != nullptr and site->station == station;
      });
  return found != sites.end() ? *found : nullptr;
}

}  // namespace mov::app
