// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a provider's fetch delivered, as the columns `fetch` writes. Pure.

#pragma once

#include <expected>
#include <optional>
#include <span>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"

namespace mov::cli {

/// A CO-OPS value's columns: a series one, a pair its observed and
/// predicted halves (or the half that came: PartialPair), wind the one
/// component the choice names.
[[nodiscard]] std::vector<core::TimeSeries> columns_of(
    fetch::coops::Result value, const CoopsChoice& choice);

/// An NDBC part's columns: those of `wanted`, in its order, that the file
/// has; every column (in the part's order) when `wanted` is empty.
[[nodiscard]] std::vector<core::TimeSeries> columns_of(
    io::Part part, std::span<const core::QuantityId> wanted);

/// The series of a plain gauge that are wanted, in the order it offers them:
/// its first when `wanted` is absent. The error is a key it does not offer.
[[nodiscard]] std::expected<std::vector<const core::gauge::OfferedSeries*>,
                            core::gauge::SeriesKey>
wanted_series(const core::gauge::OfferedSet& offered,
              const std::optional<core::gauge::SeriesKeys>& wanted);

/// A plain gauge's columns.
struct GaugeColumns {
  std::vector<core::TimeSeries> columns;
  /// From when on the height of a zero is known, if values before it became
  /// gaps.
  std::optional<core::Time> gaps_before;
  /// The series that the datum asked for does not apply to, a flow for one:
  /// they are as they came.
  std::vector<core::gauge::SeriesKey> without_datum;
};
/// Why a series is not on the datum asked for.
struct NotOnDatum {
  core::gauge::SeriesKey series;
  core::ShiftError why;
};

/// The answer's series in the order the station offers them, each with its
/// label. With `datum` every height is put on it by the series' own zero: the
/// one that came with it, else the catalog's. What is no height is named in
/// `without_datum`.
[[nodiscard]] std::expected<GaugeColumns, NotOnDatum> columns_of(
    core::gauge::Answer answer, const core::gauge::OfferedSet& offered,
    std::optional<core::VerticalDatum> datum);

/// Whether any column has a sample.
[[nodiscard]] bool has_samples(std::span<const core::TimeSeries> columns);

}  // namespace mov::cli
