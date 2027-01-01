// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QString>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"

/// The numbers of some stations at one gauge, for the table of all stations of
/// a run: those of ComparisonCard, without the series they are of.
namespace mov::app {

struct GaugeComparison {
  Derivation gauge;
  view::ComparedWith against;
  core::QuantityId quantity;
  core::TimeRange within;
  /// The stations of the run.
  std::vector<Derivation> stations;
  /// The run's name, for the texts.
  QString run;
  comparison_words::Times times;
};

/// The measures of a station. They hold no matched values: a run can have
/// thousands of stations.
struct StationNumbers {
  /// Their remark is in UTC, for a file.
  io::SkillMeasures measures;
  comparison_words::MeasureTexts texts;
  /// comparison_words::note of the peak; empty for nothing to say.
  QString note;
};

struct StationComparison {
  std::expected<StationNumbers, view::NotCompared> numbers;
  std::optional<core::VerticalDatum> run_datum;
  std::optional<core::VerticalDatum> gauge_datum;
  /// What the user did to the values (changes_of).
  std::string run_changes;
  std::string gauge_changes;
};

/// Of each station, in their order. CPU work on every sample: run it on the
/// pool.
[[nodiscard]] std::vector<StationComparison> compare_at_gauge(
    const GaugeComparison& work);

using GaugeComparisonResult =
    std::expected<std::vector<StationComparison>, fetch::Thrown>;
/// compare_at_gauge on the global pool: never cancel it, drop a result no
/// longer wanted. The pool may be done before the caller attaches its then(),
/// which then runs inside that call.
[[nodiscard]] QFuture<GaugeComparisonResult> compare_on_pool(
    GaugeComparison work);

}  // namespace mov::app
