// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io {

// The high-water-mark file (LF section 6.1): one mark per line, comma
// separated, `lon, lat, ground, observed, modeled[, difference[, distance]]`.
// v4's own files have the difference; ADCIRCModules' highWaterMarks writes the
// distance to the wet node as well (docs/model-formats.md).

/// Parses the marks of `text`; `unit` is the unit of the ground, observed and
/// modeled columns (the file does not say; nothing is converted until the
/// statistics ask).
///
///  - Blank lines are skipped (v4 made a zero mark of each).
///  - The first non-blank line is a header, skipped with a
///    `header_line_skipped` warning, when it has five to seven fields,
///    something in them, and none that looks like a number. A first line with
///    any numeric-looking field, or with another number of fields, is data, and
///    a bad one is a ParseError, not a header.
///  - A row has five to seven fields: the sixth, the difference (recomputed
///    from the others), and the seventh, the distance, are ignored. Fields are
///    trimmed. In a row of seven the sixth must be the modeled less the
///    observed elevation, to the six decimals ADCIRCModules prints: else its
///    columns have another meaning (an id before the longitude, say).
///  - The position goes through `Location::make`. The ground and observed
///    elevations go through `core::checked_elevation` (finite, at most 1e4 m
///    in magnitude), the modeled value through `core::model_value`: a value at
///    or below -999 (ADCIRC writes -99999) is `Dry`, any other must pass
///    `checked_elevation`. NaN and infinities are never accepted (the
///    statistics rely on that).
///
/// Errors: `wrong_field_count` (not five to seven fields, or seven without the
/// difference), `bad_number`, `out_of_range` (a number that does not fit a
/// double, a position that is not a Location, or an elevation beyond +-1e4 m),
/// `too_large` (more than `ctx.limits.max_elements` numbers: five per mark),
/// `empty_input` (no mark at all, a header alone included), Cancelled
/// (`ctx.stop`, polled every 1024 rows). The line and the byte column of the
/// field are in the ParseError.
[[nodiscard]] std::expected<Read<std::vector<core::HighWaterMark>>, Error>
parse_hwm_csv(std::string_view text, core::LengthUnit unit,
              const ReadContext& ctx);

/// parse_hwm_csv on a file.
[[nodiscard]] std::expected<Read<std::vector<core::HighWaterMark>>, Error>
read_hwm_csv(const std::filesystem::path& path, core::LengthUnit unit,
             const ReadContext& ctx);

/// `marks` as such a file, which parse_hwm_csv reads: v4's six columns, under
/// a header that names `unit`, rows ended by CRLF.
///
///   longitude,latitude,ground (m),observed (m),modeled (m),modeled - observed (m)
///   -90.1,29.9,0.5,1,1.5,0.5
///   -90.3,30,0,1,-99999,
///
/// A mark where the model is dry has ADCIRC's -99999 and no difference. Heights
/// have at most nine decimals, on which the classes compare them; so what a
/// survey or a model wrote in `unit` reads back as the same marks. `unit` is
/// that of the file they are from: in a smaller one a wet mark could fall below
/// core::dry_threshold.
[[nodiscard]] std::string format_hwm_csv(
    std::span<const core::HighWaterMark> marks, core::LengthUnit unit);

}  // namespace mov::io
