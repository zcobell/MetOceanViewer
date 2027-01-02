// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string>

#include "mov/app/station_facts.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"

/// The parts of a row of the statistics' file (io::SkillRow), as the app knows
/// them.
namespace mov::app {

[[nodiscard]] io::SkillStation skill_station(const StationFacts& facts);

/// What the user did to a series, and stated of it. Empty for none, and for
/// null.
[[nodiscard]] std::string changes_of(const view::ShownSeries* series);

/// `peak_remark` is comparison_words::peak_remark's.
[[nodiscard]] io::SkillMeasures skill_measures(const view::Compared& compared,
                                               std::string peak_remark);

/// SkillRow::compared_with.
[[nodiscard]] std::string skill_reference(const view::ComparedWith& against);

}  // namespace mov::app
