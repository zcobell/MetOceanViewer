// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/fetched.hpp"

#include <algorithm>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"

namespace mov::cli {

namespace {

core::TimeSeries component_of(fetch::coops::WindSeries wind,
                              WindComponent component) {
  switch (component) {
    case WindComponent::speed:
      return std::move(wind.speed);
    case WindComponent::direction:
      return std::move(wind.direction);
    case WindComponent::gust:
      break;
  }
  return std::move(wind.gust);
}

}  // namespace

std::vector<core::TimeSeries> columns_of(fetch::coops::Result value,
                                         const CoopsChoice& choice) {
  using Columns = std::vector<core::TimeSeries>;
  return std::visit(
      core::Overloaded{
          [](core::TimeSeries&& s) { return Columns{std::move(s)}; },
          [](core::ObsVsPred p) {
            return Columns{std::move(p.observed), std::move(p.predicted)};
          },
          [](fetch::coops::PartialPair p) {
            return Columns{std::move(p.present)};
          },
          [&](fetch::coops::WindSeries&& w) {
            // A wind product always comes with its component (CoopsChoice).
            return Columns{component_of(
                std::move(w),
                choice.wind_component().value_or(WindComponent::speed))};
          }},
      std::move(value));
}

std::vector<core::TimeSeries> columns_of(
    io::Part part, std::span<const core::QuantityId> wanted) {
  auto columns = std::move(part).into_columns();
  std::vector<core::TimeSeries> out;
  if (wanted.empty()) {
    for (auto& [key, series] : columns) {
      out.push_back(std::move(series));
    }
    return out;
  }
  for (const core::QuantityId& quantity : wanted) {
    const auto it = columns.find(io::ColumnKey{.quantity = quantity});
    if (it != columns.end()) {
      out.push_back(std::move(it->second));
    }
  }
  return out;
}

bool has_samples(std::span<const core::TimeSeries> columns) {
  return std::ranges::any_of(
      columns, [](const core::TimeSeries& s) { return not s.times().empty(); });
}

}  // namespace mov::cli
