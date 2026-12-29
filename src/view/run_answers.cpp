// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/run_answers.hpp"

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/time.hpp"
#include "mov/view/civil_time.hpp"

namespace mov::view {

namespace {

template <class T>
void take(std::optional<Answer<T>>& mine, const std::optional<Answer<T>>& given,
          AnsweredBy by) {
  if (given and not(mine and mine->by == AnsweredBy::file)) {
    mine = Answer<T>{.value = given->value, .by = by};
  }
}

template <class T>
void take(Answer<T>& mine, const Answer<T>& given, AnsweredBy by) {
  if (mine.by != AnsweredBy::file) {
    mine = Answer<T>{.value = given.value, .by = by};
  }
}

}  // namespace

StartEntry start_entry(core::Time time) {
  const auto day = std::chrono::floor<std::chrono::days>(time);
  const std::string text = format_civil_time(
      {.date = day,
       .time_of_day = std::chrono::floor<std::chrono::minutes>(time - day)});
  // "Sep 5, 2004 00:00"
  const std::size_t gap = text.rfind(' ');
  return {.date = text.substr(0, gap), .time = text.substr(gap + 1)};
}

RunAnswers first_answers() {
  return {.crs = {.value = std::to_string(core::Epsg::wgs84().code())},
          .start = {.value = {.date = {}, .time = "00:00"}}};
}

RunAnswers with_given(RunAnswers answers, const RunAnswers& given,
                      AnsweredBy by) {
  if (not core::ascii::trim(given.crs.value).empty()) {
    take(answers.crs, given.crs, by);
  }
  take(answers.datum, given.datum, by);
  take(answers.units, given.units, by);
  if (not core::ascii::trim(given.start.value.date).empty()) {
    take(answers.start, given.start, by);
  }
  return answers;
}

}  // namespace mov::view
