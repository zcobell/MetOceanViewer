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
#include <vector>

#include "mov/app/display_task.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// The answer of the first of `entries` that passes `wanted`; null for none.
template <class Entry, std::predicate<const Entry&> Wanted>
[[nodiscard]] SharedAnswer first_answer(const std::vector<Entry>& entries,
                                        Wanted wanted) {
  const auto found = std::ranges::find_if(entries, wanted);
  return found != entries.end() ? found->answer : nullptr;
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
  Q_EMIT replaced();
  drop_on_pool(std::move(old));  // years of minutes, perhaps
}

SharedAnswer SavedAnswers::find(const view::Question& asked) const {
  return first_answer(entries_, [&asked](const Entry& entry) {
    return entry.standing == Standing::given and
           view::same_question(entry.answer->asked, asked);
  });
}

SharedAnswer SavedAnswers::find(const view::Question& asked,
                                const core::TimeRange& at) const {
  return first_answer(entries_, [&](const Entry& entry) {
    return entry.standing == Standing::given and entry.answer->at == at and
           view::same_question(entry.answer->asked, asked);
  });
}

bool SavedAnswers::move_all(const view::Question& asked, Standing from,
                            Standing to) {
  // A loop: it changes what it finds, and says whether it found any.
  bool moved = false;
  for (Entry& entry : entries_) {
    if (entry.standing == from and
        view::same_question(entry.answer->asked, asked)) {
      entry.standing = to;
      moved = true;
    }
  }
  return moved;
}

void SavedAnswers::set_aside(const view::Question& asked) {
  move_all(asked, Standing::given, Standing::aside);
}

bool SavedAnswers::put_back(const view::Question& asked) {
  return move_all(asked, Standing::aside, Standing::given);
}

bool SavedAnswers::is_aside(const view::Question& asked) const {
  return std::ranges::any_of(entries_, [&asked](const Entry& entry) {
    return entry.standing == Standing::aside and
           view::same_question(entry.answer->asked, asked);
  });
}

void SavedAnswers::spend(const view::Question& asked) {
  move_all(asked, Standing::given, Standing::spent);
  move_all(asked, Standing::aside, Standing::spent);
}

std::optional<SavedAnswers::Place> SavedAnswers::place_of(
    const view::StationRef& station) const {
  const SharedAnswer of_it =
      first_answer(entries_, [&station](const Entry& entry) {
        return view::station_of(view::from_saved(entry.answer->asked.choice)) ==
               station;
      });
  return of_it != nullptr ? std::optional{Place{.name = of_it->name,
                                                .location = of_it->location}}
                          : std::nullopt;
}

}  // namespace mov::app
