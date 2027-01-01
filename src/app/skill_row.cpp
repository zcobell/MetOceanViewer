// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/skill_row.hpp"

#include <QString>
#include <array>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/station_facts.hpp"
#include "mov/core/joined.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"

namespace mov::app {

io::SkillStation skill_station(const StationFacts& facts) {
  return {.source = facts.label.toStdString(),
          .id = facts.id.toStdString(),
          .name = facts.name == facts.id ? std::string{}
                                         : facts.name.toStdString()};
}

std::string changes_of(const view::ShownSeries* series) {
  if (series == nullptr) {
    return {};
  }
  const view::SeriesNote& note = series->note();
  return core::joined(std::array<std::string_view, 2>{note.moved, note.stated} |
                          std::views::filter([](std::string_view part) {
                            return not part.empty();
                          }),
                      "; ");
}

io::SkillMeasures skill_measures(const view::Compared& compared,
                                 std::string peak_remark) {
  const view::TimeSpan time = view::time_compared(compared);
  io::SkillMeasures made{.matched_times = compared.matched.values().size(),
                         .first = time.first,
                         .last = time.last,
                         .skill = compared.skill,
                         .peak = {},
                         .peak_remark = std::move(peak_remark)};
  // Not above: there GCC 14 takes it, optimized, for one that is destroyed
  // before it is made.
  made.peak = compared.peak;
  return made;
}

std::string skill_reference(const view::ComparedWith& against) {
  return std::holds_alternative<view::PredictedTide>(against) ? "predicted tide"
                                                              : "observed";
}

}  // namespace mov::app
