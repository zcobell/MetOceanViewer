// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/kept_answers.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/all_stations_plan.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/pair_question.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::size_t samples_of(const GaugeAnswer& answer) {
  const auto* const fetched =
      answer.arrival
          ? std::get_if<std::shared_ptr<const RawSeries>>(&answer.arrival->raw)
          : nullptr;
  return fetched != nullptr ? samples_in(**fetched) : 0;
}

}  // namespace

KeptAnswers::~KeptAnswers() { clear(); }

const GaugeAnswer* KeptAnswers::find(const PairQuestion& question) const {
  const auto of_gauge = answers_.find(question.series);
  if (of_gauge == answers_.end()) {
    return nullptr;
  }
  const auto found =
      std::ranges::find_if(of_gauge->second, [&](const GaugeAnswer& answer) {
        return answers(answer.question, question);
      });
  return found != of_gauge->second.end() ? &*found : nullptr;
}

void KeptAnswers::keep(GaugeAnswer answer) {
  std::vector<GaugeAnswer>& of_gauge = answers_[answer.question.series];
  drop_if(of_gauge, [&answer](const GaugeAnswer& old) {
    return answers(answer.question, old.question);
  });
  const std::size_t more = samples_of(answer);
  if (samples_ + more <= most_) {
    samples_ += more;
    of_gauge.push_back(std::move(answer));
  }
}

void KeptAnswers::keep_only_for(const AllStationsPlan& plan) {
  // A gauge that is not asked in this time may be in the next: null for it.
  std::multimap<view::StationRef, const PairQuestion*> asked;
  std::ranges::transform(
      plan.tasks, std::inserter(asked, asked.end()), [](const GaugeTask& task) {
        return std::pair{task.gauge, std::get_if<PairQuestion>(&task.data)};
      });
  const auto is_needless = [&asked](const GaugeAnswer& answer) {
    const auto [first, last] = asked.equal_range(
        std::visit([](const auto& gauge) { return view::StationRef{gauge}; },
                   answer.question.series.gauge));
    return std::ranges::none_of(
        std::ranges::subrange{first, last} | std::views::values,
        [&answer](const PairQuestion* question) {
          return question == nullptr or same_series(*question, answer.question);
        });
  };
  std::ranges::for_each(answers_ | std::views::values,
                        [&](std::vector<GaugeAnswer>& of_gauge) {
                          drop_if(of_gauge, is_needless);
                        });
  std::erase_if(answers_,
                [](const auto& entry) { return entry.second.empty(); });
}

void KeptAnswers::clear() {
  samples_ = 0;
  if (not answers_.empty()) {
    drop_on_pool(std::exchange(answers_, {}));
  }
}

template <class IsNeedless>
void KeptAnswers::drop_if(std::vector<GaugeAnswer>& of_gauge,
                          IsNeedless is_needless) {
  const auto needless =
      std::ranges::partition(of_gauge, std::not_fn(is_needless));
  if (needless.empty()) {
    return;
  }
  samples_ -=
      std::ranges::fold_left(needless | std::views::transform(samples_of),
                             std::size_t{0}, std::plus{});
  drop_on_pool(
      std::vector<GaugeAnswer>(std::make_move_iterator(needless.begin()),
                               std::make_move_iterator(needless.end())));
  of_gauge.erase(needless.begin(), needless.end());
}

}  // namespace mov::app
