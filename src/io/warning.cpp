// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/warning.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace mov::io {

namespace {

// Indexed by the enumerator's value; the static_assert keeps it in step.
constexpr std::array<std::string_view, 64> tokens{
    "times_reordered",
    "duplicate_times_dropped",
    "conflicting_duplicate_times",
    "legacy_sentinel_masked",
    "nonfinite_masked",
    "unrecognized_unit",
    "partial_record_dropped",
    "fewer_snapshots_than_header",
    "more_snapshots_than_header",
    "epoch_used",
    "time_precision_dropped",
    "header_line_skipped",
    "duplicate_station_id_renamed",
    "invalid_utf8_replaced",
    "foreign_cf",
    "crs_assumed",
    "crs_approximate",
    "datum_unknown",
    "tz_assumed_utc",
    "skipped_variable",
    "minor_newer",
    "unknown_provider",
    "unknown_quantity",
    "legacy_dialect",
    "row_shape_changed",
    "empty_station",
    "header_units_disagree",
    "value_reads_as_missing",
    "station_id_not_written",
    "rows_omitted",
    "crs_mismatch",
    "cold_start_differs",
    "coordinates_from_first_step",
    "unit_converted",
    "station_name_substituted",
    "native_position_dropped",
    "variable_renamed",
    "station_id_substituted",
    "quality_flags_ignored",
    "flagged_samples_masked",
    "suspect_samples_kept",
    "provisional_samples",
    "unknown_sensor",
    "station_skipped",
    "qualified_samples",
    "series_skipped",
    "validity_ignored",
    "newer_content_ignored",
    "station_lists_disagree",
    "station_axes_exchanged",
    "station_axes_judged_exchanged",
    "station_axes_uncertain",
    "wind_unit_ignored",
    "extra_station_lines",
    "session_layer_dropped",
    "session_settings_unfit",
    "session_station_dropped",
    "session_selection_dropped",
    "session_answer_dropped",
    "session_pair_dropped",
    "session_compare_dropped",
    "session_measure_replaced",
    "session_datum_dropped",
    "session_range_replaced",
};

static_assert(static_cast<std::size_t>(WarningCode::session_range_replaced) +
                      1 ==
                  tokens.size(),
              "a WarningCode has no token");

}  // namespace

std::string_view to_token(WarningCode code) noexcept {
  return tokens[static_cast<std::size_t>(code)];
}

}  // namespace mov::io
