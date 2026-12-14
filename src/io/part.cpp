// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/part.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <compare>
#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

/// The accumulator's and clip's access to a part's map: they keep each key
/// with its own series (a unit conversion keeps the quantity).
struct PartAccess {
  [[nodiscard]] static Part::Columns& columns(Part& p) { return p.columns_; }
};

namespace {

[[nodiscard]] std::string_view standard_name(const core::QuantityId& q) {
  const auto* generic = std::get_if<core::GenericQuantity>(&q);
  return generic != nullptr ? generic->standard_name() : std::string_view{};
}

[[nodiscard]] bool metas_agree(const core::SeriesMeta& a,
                               const core::SeriesMeta& b) {
  return a.quantity() == b.quantity() and a.label() == b.label() and
         a.datum() == b.datum();
}

/// `s` in the unit of `first`, by core::convert; S a TimeSeries or a
/// DailySeries.
template <class S>
[[nodiscard]] std::expected<S, UnitMismatch> converted_to(
    const core::SeriesMeta& first, S s) {
  const auto& to = first.unit();
  const auto& from = s.meta().unit();
  if (to == from) {
    return s;
  }
  const UnitMismatch mismatch{.column = ColumnKey{.quantity = first.quantity()},
                              .first = to,
                              .other = from};
  if (not to or not from) {
    return std::unexpected{mismatch};
  }
  auto converted = core::convert(std::move(s), *to);
  if (not converted) {
    return std::unexpected{mismatch};
  }
  return *std::move(converted);
}

/// One column being folded: its metadata (the first part's) and its rows,
/// strictly increasing by construction; the TimeSeries is built once.
struct Rows {
  core::SeriesMeta meta;
  core::TimeAxis times;
  std::vector<core::Sample> samples;
};

/// The left-biased union of every part added, column by column.
class Accumulator {
 public:
  /// Folds `p` in after the parts before it.
  [[nodiscard]] std::expected<void, MergeError> add(Part p) {
    for (auto& [key, series] : std::move(p).into_columns()) {
      const auto found = columns_.find(key);
      if (found == columns_.end()) {
        auto parts = std::move(series).into_parts();
        columns_.emplace(key, Rows{.meta = std::move(parts.meta),
                                   .times = std::move(parts.times),
                                   .samples = std::move(parts.samples)});
        continue;
      }
      if (not metas_agree(found->second.meta, series.meta())) {
        return std::unexpected{MetaMismatch{.column = key}};
      }
      auto converted = to_unit_of(found->second.meta, std::move(series));
      if (not converted) {
        return std::unexpected{std::move(converted).error()};
      }
      unite(key, found->second, std::move(*converted));
    }
    return {};
  }

  /// The union and the rows dropped.
  [[nodiscard]] Combined finish() && {
    Part out;
    for (auto& [key, rows] : columns_) {
      // Strictly increasing by construction: make cannot fail.
      auto series = core::TimeSeries::make(
          std::move(rows.times), std::move(rows.samples), std::move(rows.meta));
      PartAccess::columns(out).emplace(key, *std::move(series));
    }
    return Combined{.part = std::move(out), .dropped = std::move(tally_)};
  }

 private:
  /// The rows of `s` into `rows`, the existing rows winning ties.
  void unite(const ColumnKey& key, Rows& rows, core::TimeSeries s) {
    auto incoming = std::move(s).into_parts();
    if (incoming.times.empty()) {
      return;
    }
    if (rows.times.empty() or rows.times.back() < incoming.times.front()) {
      // Disjoint and in order: an append, nothing dropped.
      rows.times.insert(rows.times.end(), incoming.times.begin(),
                        incoming.times.end());
      rows.samples.insert(rows.samples.end(), incoming.samples.begin(),
                          incoming.samples.end());
      return;
    }
    const std::size_t total = rows.times.size() + incoming.times.size();
    core::TimeAxis times(total);
    std::vector<core::Sample> samples(total);
    // Both are strictly increasing in time, so set_union is the merge step
    // of a merge sort that, on equal times, copies the existing row only
    // (left bias). The rows are (time, sample) pairs written through a zip.
    assert(rows.times.size() == rows.samples.size() and
           incoming.times.size() == incoming.samples.size());
    const auto time_of = [](const auto& row) { return std::get<0>(row); };
    auto out = std::views::zip(times, samples);
    const auto merged = std::ranges::set_union(
        std::views::zip(rows.times, rows.samples),
        std::views::zip(incoming.times, incoming.samples), out.begin(), {},
        time_of, time_of);
    const auto kept = static_cast<std::size_t>(merged.out - out.begin());
    times.resize(kept);
    samples.resize(kept);
    const std::size_t dropped = total - kept;
    if (dropped > 0) {
      tally_.dropped[key] += dropped;
    }
    rows.times = std::move(times);
    rows.samples = std::move(samples);
  }

  std::map<ColumnKey, Rows> columns_;
  DropTally tally_;
};

}  // namespace

std::strong_ordering operator<=>(const ColumnKey& a, const ColumnKey& b) {
  if (const auto c = a.quantity.index() <=> b.quantity.index(); c != 0) {
    return c;
  }
  if (const auto c = core::token(a.quantity) <=> core::token(b.quantity);
      c != 0) {
    return c;
  }
  return standard_name(a.quantity) <=> standard_name(b.quantity);
}

std::string format(const ColumnKey& key) {
  return std::string{core::token(key.quantity)};
}

std::expected<void, DuplicateColumn> Part::insert(core::TimeSeries series) {
  ColumnKey key = ColumnKey::of(series);
  if (columns_.contains(key)) {
    return std::unexpected{DuplicateColumn{.column = std::move(key)}};
  }
  columns_.emplace(std::move(key), std::move(series));
  return {};
}

DropTally operator+(DropTally a, const DropTally& b) {
  for (const auto& [key, count] : b.dropped) {
    a.dropped[key] += count;
  }
  return a;
}

std::expected<core::TimeSeries, UnitMismatch> to_unit_of(
    const core::SeriesMeta& first, core::TimeSeries s) {
  return converted_to(first, std::move(s));
}

std::expected<core::DailySeries, UnitMismatch> to_unit_of(
    const core::SeriesMeta& first, core::DailySeries s) {
  return converted_to(first, std::move(s));
}

std::expected<Read<core::DailySeries>, MergeError> fold_daily(
    const core::DailySeries& first, std::vector<core::DailySeries> rest) {
  const core::SeriesMeta& meta = first.meta();
  const core::usgs::StatisticId statistic = first.statistic();
  std::map<std::chrono::local_days, core::Sample> by_day;
  std::size_t dropped = 0;
  const auto add = [&](const core::DailySeries& d) {
    const auto days = d.days();
    const auto samples = d.samples();
    for (std::size_t i = 0; i < days.size(); ++i) {
      dropped += by_day.emplace(days[i], samples[i]).second ? 0U : 1U;
    }
  };
  add(first);
  for (core::DailySeries& d : rest) {
    if (not metas_agree(meta, d.meta()) or not(d.statistic() == statistic)) {
      return std::unexpected{
          MetaMismatch{.column = ColumnKey{.quantity = meta.quantity()}}};
    }
    auto converted = to_unit_of(meta, std::move(d));
    if (not converted) {
      return std::unexpected{std::move(converted).error()};
    }
    add(*converted);
  }
  std::vector<std::chrono::local_days> days;
  std::vector<core::Sample> samples;
  days.reserve(by_day.size());
  samples.reserve(by_day.size());
  for (const auto& [day, sample] : by_day) {
    days.push_back(day);
    samples.push_back(sample);
  }
  std::vector<Warning> warnings;
  if (dropped > 0) {
    warnings.push_back(
        Warning{.code = WarningCode::duplicate_times_dropped,
                .subject = format(ColumnKey{.quantity = meta.quantity()}),
                .count = dropped});
  }
  // Days from a map: strictly increasing, so make cannot fail.
  return Read<core::DailySeries>{
      .value = *core::DailySeries::make(meta, std::move(days),
                                        std::move(samples), statistic),
      .warnings = std::move(warnings)};
}

std::expected<Combined, MergeError> combine(Part a, Part b) {
  Accumulator acc;
  if (auto added = acc.add(std::move(a)); not added) {
    return std::unexpected{std::move(added).error()};
  }
  if (auto added = acc.add(std::move(b)); not added) {
    return std::unexpected{std::move(added).error()};
  }
  return std::move(acc).finish();
}

std::expected<Read<Part>, MergeError> fold(std::vector<Part> parts) {
  Accumulator acc;
  for (Part& p : parts) {
    if (auto added = acc.add(std::move(p)); not added) {
      return std::unexpected{std::move(added).error()};
    }
  }
  Combined all = std::move(acc).finish();
  return Read<Part>{
      .value = std::move(all.part),
      .warnings = core::to_vector(
          all.dropped.dropped | std::views::transform([](const auto& dropped) {
            const auto& [key, count] = dropped;
            return Warning{.code = WarningCode::duplicate_times_dropped,
                           .subject = format(key),
                           .count = count};
          }))};
}

Part clip(Part part, core::TimeRange range) {
  for (core::TimeSeries& series :
       PartAccess::columns(part) | std::views::values) {
    series = core::slice(std::move(series), range);
  }
  return part;
}

}  // namespace mov::io
