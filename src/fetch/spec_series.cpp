// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/series.hpp"
#include "mov/io/part.hpp"

namespace mov::fetch {

namespace {

using Columns = std::vector<core::TimeSeries>;

/// The columns in order, moved in.
template <class... S>
Columns columns(S&&... series) {
  Columns out;
  out.reserve(sizeof...(S));
  (out.push_back(std::forward<S>(series)), ...);
  return out;
}

}  // namespace

Columns series_of(coops::Result value) {
  return std::visit(
      core::Overloaded{
          [](core::TimeSeries s) { return columns(std::move(s)); },
          [](core::ObsVsPred p) {
            return columns(std::move(p.observed), std::move(p.predicted));
          },
          [](coops::PartialPair p) { return columns(std::move(p.present)); },
          [](coops::WindSeries w) {
            return columns(std::move(w.speed), std::move(w.direction),
                           std::move(w.gust));
          }},
      std::move(value));
}

Columns series_of(io::Part part) {
  auto by_key = std::move(part).into_columns();
  Columns out;
  out.reserve(by_key.size());
  for (auto& [key, series] : by_key) {
    out.push_back(std::move(series));
  }
  return out;
}

StationSeries series_of(
    std::variant<core::TimeSeries, core::DailySeries> value) {
  return std::visit(
      core::Overloaded{
          [](core::TimeSeries&& s) -> StationSeries {
            return columns(std::move(s));
          },
          [](core::DailySeries&& d) -> StationSeries { return std::move(d); }},
      std::move(value));
}

}  // namespace mov::fetch
