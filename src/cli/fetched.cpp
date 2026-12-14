// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/fetched.hpp"

#include <algorithm>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/series.hpp"
#include "mov/io/part.hpp"

namespace mov::cli {

std::vector<core::TimeSeries> columns_of(fetch::coops::Result value,
                                         const CoopsChoice& choice) {
  auto* wind = std::get_if<fetch::coops::WindSeries>(&value);
  if (wind == nullptr) {
    return fetch::series_of(std::move(value));
  }
  // A wind product always comes with its component (CoopsChoice).
  std::vector<core::TimeSeries> one;
  switch (choice.wind_component().value_or(WindComponent::speed)) {
    case WindComponent::speed:
      one.push_back(std::move(wind->speed));
      break;
    case WindComponent::direction:
      one.push_back(std::move(wind->direction));
      break;
    case WindComponent::gust:
      one.push_back(std::move(wind->gust));
      break;
  }
  return one;
}

std::vector<core::TimeSeries> columns_of(
    io::Part part, std::span<const core::QuantityId> wanted) {
  auto columns = fetch::series_of(std::move(part));
  if (wanted.empty()) {
    return columns;
  }
  std::vector<core::TimeSeries> out;
  for (const core::QuantityId& quantity : wanted) {
    const auto it = std::ranges::find(
        columns, quantity,
        [](const core::TimeSeries& s) { return s.meta().quantity(); });
    if (it != columns.end()) {
      out.push_back(std::move(*it));
    }
  }
  return out;
}

bool has_samples(std::span<const core::TimeSeries> columns) {
  return std::ranges::any_of(
      columns, [](const core::TimeSeries& s) { return not s.times().empty(); });
}

}  // namespace mov::cli
