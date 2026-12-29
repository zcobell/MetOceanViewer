// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "mov/core/datum.hpp"
#include "mov/core/time.hpp"
#include "mov/io/adcirc_ascii.hpp"

/// What the files of one run of ADCIRC have in common, as the user answers it
/// in Add data's pane (docs/phase6-design.md section 2.7), and who answered.
namespace mov::view {

/// The datum of the water levels, or that nobody states one.
struct DatumAnswer {
  std::optional<core::VerticalDatum> stated;
  friend bool operator==(const DatumAnswer&, const DatumAnswer&) = default;
};
/// The start of the run in UTC, as typed.
struct StartEntry {
  std::string date{};
  std::string time{};
  friend bool operator==(const StartEntry&, const StartEntry&) = default;
};
/// `time` as the two fields show it, to the minute.
[[nodiscard]] StartEntry start_entry(core::Time time);

/// Who gave an answer.
enum class AnsweredBy : std::uint8_t {
  /// Nobody: it is what the form starts with.
  preset,
  /// The user, of a run added before this one.
  remembered,
  /// The file, or where the file came from.
  file,
  /// The user, for this file.
  user,
  /// The user, for another file of the run, with leave to use it for this one.
  run,
};
/// Whether a file may be read with such an answer though nobody saw it there.
[[nodiscard]] constexpr bool is_vouched_for(AnsweredBy by) noexcept {
  return by != AnsweredBy::preset and by != AnsweredBy::remembered;
}

/// Whether the user gave it, now or before: only that is handed on. What a form
/// starts with, and what one file says of itself, is nothing to say of others.
[[nodiscard]] constexpr bool is_entered(AnsweredBy by) noexcept {
  return by != AnsweredBy::preset and by != AnsweredBy::file;
}

template <class T>
struct Answer {
  T value;
  AnsweredBy by{AnsweredBy::preset};
  friend bool operator==(const Answer&, const Answer&) = default;
};

struct RunAnswers {
  /// The number of the coordinate system (EPSG), as typed.
  Answer<std::string> crs;
  /// None while the user has not answered. Asked only of water levels.
  std::optional<Answer<DatumAnswer>> datum{};
  /// Of the files that do not say it, which are the ASCII ones. None while the
  /// user has not answered: units_of (run_form.hpp) has what holds then.
  std::optional<Answer<io::AdcircUnits>> units{};
  /// Of the files that do not say it.
  Answer<StartEntry> start{};
  friend bool operator==(const RunAnswers&, const RunAnswers&) = default;
};
/// What a form starts with when nothing was answered before: longitudes and
/// latitudes, and midnight.
[[nodiscard]] RunAnswers first_answers();

/// `answers` with those that `given` has, now answered `by` it. What a file
/// says itself stays. An entry that is blank in `given` was not given.
[[nodiscard]] RunAnswers with_given(RunAnswers answers, const RunAnswers& given,
                                    AnsweredBy by);

}  // namespace mov::view
