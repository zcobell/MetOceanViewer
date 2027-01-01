// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>

#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/quantity.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/pairing.hpp"

/// What is said of a station of a run that was compared with its gauge.
namespace mov::app {

/// What the words need beside the result.
struct RowContext {
  StationSources stations;
  /// Those that the pairs are of.
  const view::PairingInputs& inputs;
  const core::QuantityId& quantity;
  const QString& run;
  comparison_words::Times times;
};

/// As the table has it.
[[nodiscard]] PairRow table_row(const StationResult& result,
                                const RowContext& context);

/// As the file has it: all digits, and its texts in UTC.
[[nodiscard]] io::SkillRow file_row(const StationResult& result,
                                    const RowContext& context);

}  // namespace mov::app
