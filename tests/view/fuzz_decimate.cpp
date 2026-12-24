// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: decimate and visible_range (docs/chart-design.md
// sections 5.2 and 5.3) over any series, window and column count. The input
// is a 28-byte header, then 3-byte samples:
//
//   0       flags: bit 0 aims the window at the samples; bit 1 keeps the
//           start near 1970; bit 2 lets steps reach 2^63 ms (else 2^17);
//           bit 3 allows all 65,536 columns (else 2,048, for speed); the
//           high four bits move an aimed window by -8 to 7 ms
//   1-2     columns, less one
//   3       how often the samples repeat (1 to 256), so that a short input
//           reaches the cap of 256 polylines
//   4-11    the first sample's time
//   12-19   the window's start (aimed: which sample it starts at)
//   20-27   the window's span less one (aimed: a share of the series, halved
//           by the top six bits)
//   28-     samples: a byte (below 64 Missing, below 80 Dry, else a value of
//           few levels, so ties are common) and a 16-bit step, 10 bits of
//           size and 6 of shift
//
// decimate must equal decimate_oracle.hpp's plain reading of the rules, and
// keep its bounds; visible_range must equal a scan. Multi-byte fields are
// little-endian.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "decimate_oracle.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/plot_series.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace core = mov::core;
namespace view = mov::view;
using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t header_size = 28;
constexpr std::size_t record_size = 3;
constexpr std::size_t most_samples = 2'048;
constexpr std::int64_t int64_min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t int64_max = std::numeric_limits<std::int64_t>::max();

void require(bool condition) {
  if (not condition) {
    std::abort();
  }
}

/// The little-endian number in `bytes`, at most 8 of them.
std::uint64_t number(Bytes bytes) {
  std::uint64_t out = 0;
  for (std::size_t i = bytes.size(); i > 0; --i) {
    out = (out << 8U) | bytes[i - 1];
  }
  return out;
}

/// a + b, stopping at int64's largest.
std::int64_t saturated_sum(std::int64_t a, std::uint64_t b) {
  const std::uint64_t room =
      static_cast<std::uint64_t>(int64_max) - static_cast<std::uint64_t>(a);
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) +
                                   std::min(b, room));
}

core::Sample sample_of(std::uint8_t kind) {
  if (kind < 64) {
    return core::Sample{core::Missing{}};
  }
  if (kind < 80) {
    return core::Sample{core::Dry{}};
  }
  if (kind == 255) {
    return core::finite_or_missing(-std::numeric_limits<double>::max());
  }
  if (kind == 254) {
    return core::finite_or_missing(-0.0);
  }
  return core::finite_or_missing(static_cast<double>(kind % 16) - 8.0);
}

core::TimeSeries series_of(Bytes header, Bytes records) {
  const bool near_1970 = (header[0] & 2U) != 0;
  const std::uint64_t shifts = (header[0] & 4U) != 0 ? 54 : 8;
  const auto start = static_cast<std::int64_t>(number(header.subspan(4, 8)));
  const std::size_t each = records.size() / record_size;
  const std::size_t count =
      std::min(each * (std::size_t{1} + header[3]), most_samples);
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  std::int64_t t = near_1970 ? start % 1'000'000 : start;
  for (std::size_t i = 0; i < count; ++i) {
    const Bytes record = records.subspan((i % each) * record_size, record_size);
    times.push_back(core::Time{std::chrono::milliseconds{t}});
    samples.push_back(sample_of(record[0]));
    if (t == int64_max) {
      break;
    }
    const std::uint64_t code = number(record.subspan(1, 2));
    t = saturated_sum(t, (1 + (code & 0x3FFU)) << ((code >> 10U) % shifts));
  }
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     core::SeriesMeta{});
  require(made.has_value());
  return *std::move(made);
}

core::TimeRange window_of(Bytes header, const core::TimeSeries& s) {
  const std::uint64_t raw_begin = number(header.subspan(12, 8));
  const std::uint64_t raw_span = number(header.subspan(20, 8));
  auto begin = static_cast<std::int64_t>(raw_begin);
  std::uint64_t span = raw_span;
  if ((header[0] & 1U) != 0 and not s.empty()) {
    const auto ms = [&s](std::size_t i) {
      return s.times()[i].time_since_epoch().count();
    };
    const std::uint64_t length = static_cast<std::uint64_t>(ms(s.size() - 1)) -
                                 static_cast<std::uint64_t>(ms(0));
    begin = ms(static_cast<std::size_t>(raw_begin % s.size()));
    const std::uint64_t nudge = header[0] >> 4U;
    begin = begin >= int64_min + 8 ? saturated_sum(begin - 8, nudge) : begin;
    const std::uint64_t share = raw_span & ((std::uint64_t{1} << 58U) - 1);
    span = (length == 0 ? share : share % length) >> (raw_span >> 58U);
  }
  begin = std::min(begin, int64_max - 1);
  const std::int64_t end = std::max(saturated_sum(begin, span), begin + 1);
  return *core::TimeRange::make(core::Time{std::chrono::milliseconds{begin}},
                                core::Time{std::chrono::milliseconds{end}});
}

std::optional<core::ValueRange> scanned_range(const core::TimeSeries& s,
                                              core::TimeRange w) {
  std::optional<core::ValueRange> out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const core::Time t = s.times()[i];
    const std::optional<double> v = s.samples()[i].value();
    if (v and w.begin() <= t and t < w.end()) {
      out = out ? core::ValueRange{.min = std::min(out->min, *v),
                                   .max = std::max(out->max, *v)}
                : core::ValueRange{.min = *v, .max = *v};
    }
  }
  return out;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size < header_size) {
    return 0;
  }
  const Bytes input{data, size};
  const Bytes header = input.first(header_size);
  const core::TimeSeries s = series_of(header, input.subspan(header_size));
  const core::TimeRange window = window_of(header, s);
  const std::size_t most_columns = (header[0] & 8U) != 0 ? 65'536 : 2'048;
  const view::ColumnGrid grid = view::ColumnGrid::make(
      window, view::Columns::clamped(
                  1 + (static_cast<std::size_t>(number(header.subspan(1, 2))) %
                       most_columns)));

  const view::PlotSeries plot = view::PlotSeries::make(s);
  const view::Decimated drawn = view::decimate(plot, grid);
  require(mov::test::view::broken_bound(drawn, grid) == nullptr);
  require(drawn == mov::test::view::expected_decimation(s, plot, grid));
  require(view::visible_range(plot, window) == scanned_range(s, window));
  return 0;
}
