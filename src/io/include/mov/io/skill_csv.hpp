// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <ostream>
#include <span>
#include <string>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"

/// How well model runs agree with their gauges, as a CSV: a row a run at a
/// gauge, which says all that its numbers are of.
namespace mov::io {

/// A station as people know it. Any of these can be empty.
struct SkillStation {
  /// The network, or the layer.
  std::string source;
  std::string id;
  std::string name;
  friend bool operator==(const SkillStation&, const SkillStation&) = default;
};

/// What a run was measured to be.
struct SkillMeasures {
  std::size_t matched_times;
  /// The first and the last time at which both have values.
  core::Time first;
  core::Time last;
  core::Skill skill;
  core::PeakResult peak;
  /// What is to say of `peak` beside its numbers, for people: why it is
  /// withheld, or that the run has a higher one elsewhere. Empty for nothing.
  std::string peak_remark;
  friend bool operator==(const SkillMeasures&, const SkillMeasures&) = default;
};

struct SkillRow {
  SkillStation run;
  /// What was done to the run's values: "raised 0.12 m, 1 h later".
  std::string run_changes;
  SkillStation gauge;
  std::string gauge_changes;
  /// "observed", or what the run is compared with in its place.
  std::string compared_with;
  core::Length distance;
  core::QuantityId quantity;
  /// Of the gauge's values.
  std::optional<core::VerticalDatum> datum;
  /// The time asked for; `last` is never at its end.
  core::TimeRange asked;
  /// Only the times that all runs of the gauge have are used. Not for the peak,
  /// which is always that of all the run's times.
  bool at_common_times;
  /// Those, or why there are none, for people.
  std::expected<SkillMeasures, std::string> measures;
  friend bool operator==(const SkillRow&, const SkillRow&) = default;
};

/// RFC 4180 with a header, rows ended by CRLF, UTF-8 without a byte order mark.
/// Texts are cells by csv_text's rule. Numbers have all their digits: reading
/// one gives the same double. Times are UTC with a `Z`.
///
/// What does not exist is an empty cell. `remark` says why a run has no
/// measures or no peak; a ratio that is empty beside other measures has no
/// remark: core defines none for these values, as no scatter index for a level
/// and no R² for a constant series.
///
/// `unit` is that of the bias, the RMSE and the peaks. `times_used` is of the
/// measures, `first_time_utc` and `last_time_utc`; a peak is always that of
/// the run's own times, as `peak_times_used` says, so it can be outside those
/// two. A peak that is held for a while has the time from its first to its
/// last sample, and `peak_delay_minutes` (positive: the model is late) is
/// between their middles; it is known to `peak_time_step_minutes`. A higher
/// value of the run that is too far from the observed peak to be the same one
/// is in `peak_modeled_beyond_reach`.
///
/// `stop` is asked before each piece of some hundred rows: Cancelled. A failed
/// stream is left to the caller, which has it.
[[nodiscard]] std::expected<void, Error> write_skill_csv(
    std::ostream& out, std::span<const SkillRow> rows,
    const core::StopToken& stop = {});

}  // namespace mov::io
