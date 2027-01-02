// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/value_axis.hpp"

/// The numbers of some stations at one gauge, for the table of all stations of
/// a run: those of ComparisonCard, without the series they are of.
namespace mov::app {

/// What is to compare: some stations of a run with their gauge. The units that
/// a Derivation names do not matter: each is derived in both systems.
struct GaugeWork {
  struct Station {
    /// Whatever the caller knows it by.
    std::size_t place;
    Derivation run;
  };
  Derivation gauge;
  view::ComparedWith against;
  core::QuantityId quantity;
  core::TimeRange within;
  std::vector<Station> stations;
};

/// The measures of a station. They hold no matched values: a run can have
/// thousands of stations.
struct StationNumbers {
  /// Their remark is in UTC, for a file.
  io::SkillMeasures measures;
  comparison_words::MeasureTexts texts;
  /// Of the observed values, for what is said of the peak.
  view::LabelNotation notation;
};

struct StationComparison {
  std::expected<StationNumbers, view::NotCompared> numbers;
  std::optional<core::VerticalDatum> run_datum;
  std::optional<core::VerticalDatum> gauge_datum;
  /// What the user did to the values (changes_of).
  std::string run_changes;
  std::string gauge_changes;
};

/// The same in the units of both systems.
template <class T>
struct InBothSystems {
  T metric;
  T english;
  [[nodiscard]] const T& in(core::UnitSystem units) const noexcept {
    return units == core::UnitSystem::english ? english : metric;
  }
};
/// So other units take no second look at the samples, which may be gone by
/// then.
using StationComparisons = InBothSystems<StationComparison>;

struct ComparedStation {
  /// GaugeWork::Station's.
  std::size_t place;
  StationComparisons comparisons;
};

/// Of each station of `work`. CPU work on every sample: run it on the pool.
[[nodiscard]] std::vector<ComparedStation> compare_at_gauge(
    const GaugeWork& work);

using GaugeWorkResult =
    std::expected<std::vector<ComparedStation>, fetch::Thrown>;
/// compare_at_gauge on the global pool: never cancel it, drop a result no
/// longer wanted. The pool may be done before the caller attaches its then(),
/// which then runs inside that call.
[[nodiscard]] QFuture<GaugeWorkResult> compare_on_pool(GaugeWork work);

}  // namespace mov::app
