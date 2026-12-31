// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_range_field.hpp"

#include <QObject>
#include <QString>
#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/time.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

CompareRangeField::CompareRangeField(const CompareSet& set, CompareData& data,
                                     const Query& query, const Clock& clock,
                                     const DisplaySetting& display,
                                     QObject* parent)
    : RangeField{clock, display, parent},
      set_{&set},
      data_{&data},
      query_{&query} {
  QObject::connect(data_, &CompareData::rangeChanged, this,
                   &RangeField::rangeChanged);
  // The Query's range is shown while the set has none.
  QObject::connect(query_, &Query::rangeChanged, this,
                   &RangeField::rangeChanged);
  // The last member takes the range with it, untold by CompareData.
  QObject::connect(set_, &CompareSet::removed, this, &RangeField::rangeChanged);
  // A gauge beside files' stations: the range is asked for from then on.
  QObject::connect(set_, &CompareSet::added, this, &RangeField::rangeChanged);
  QObject::connect(set_, &CompareSet::choiceChanged, this,
                   &RangeField::rangeNotesChanged);
}

CompareRangeField::~CompareRangeField() = default;

std::vector<view::StationChoice> CompareRangeField::served() const {
  return core::filter_map(set_->members(), [](const auto& member) {
    return member
        .transform(
            [](const Member& m) { return view::station_choice(m.choice); })
        .and_then([](view::StationChoice choice) {
          return view::source_of(choice) ? std::optional{std::move(choice)}
                                         : std::nullopt;
        });
  });
}

bool CompareRangeField::has_file() const {
  return std::ranges::any_of(set_->members(), [](const auto& member) {
    return member and not view::source_of(view::station_choice(member->choice));
  });
}

bool CompareRangeField::of_files() const {
  return has_file() and not set_->any_fetched();
}

core::QueryRange CompareRangeField::asked_range() const {
  const CompareRange* const range = data_->range();
  return range != nullptr ? asked_of(*range) : query_->request().range;
}

std::optional<core::TimeRange> CompareRangeField::session_instants() const {
  return data_->session_instants();
}

view::DayLimits CompareRangeField::day_limits(
    std::chrono::sys_days today) const {
  if (has_file()) {
    return {.earliest = std::nullopt,
            .today = today,
            .horizon = view::Horizon::predictions};
  }
  const std::vector<view::StationChoice> choices = served();
  if (choices.empty()) {
    return view::day_limits(view::NoStation{}, today);
  }
  const auto limits =
      choices | std::views::transform([today](const auto& choice) {
        return view::day_limits(choice, today);
      });
  return std::ranges::fold_left(limits, limits.front(), &view::either);
}

QString CompareRangeField::rangeNote() const {
  if (std::ranges::none_of(set_->members(),
                           [](const auto& m) { return m.has_value(); })) {
    return QStringLiteral("Add a station to compare first");
  }
  return of_files() ? data_from_a_file() : QString{};
}

QString CompareRangeField::historyNote() const {
  // The network whose data go back furthest: the days before it are nobody's.
  const std::vector<view::StationChoice> choices = served();
  const auto today = today_there();
  const auto furthest =
      std::ranges::min_element(choices, {}, [today](const auto& choice) {
        return view::day_limits(choice, today).earliest;
      });
  const auto network =
      furthest != choices.end()
          ? view::source_of(*furthest).and_then(&view::network_index)
          : std::nullopt;
  return network ? QString::fromStdString(view::history_note(
                       network->label(), view::history_limit(*network)))
                 : QString{};
}

void CompareRangeField::choose(const core::QueryRange& range) {
  if (range != asked_range()) {
    fetch(range);
  }
}

void CompareRangeField::fetch(const core::QueryRange& range) {
  data_->set_range(range);
}

}  // namespace mov::app
