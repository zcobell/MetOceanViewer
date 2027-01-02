// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/cli/fetched.hpp"

#include <algorithm>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/series.hpp"
#include "mov/io/part.hpp"

namespace mov::cli {

namespace gauge = core::gauge;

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

std::expected<std::vector<const gauge::OfferedSeries*>, gauge::SeriesKey>
wanted_series(const gauge::OfferedSet& offered,
              const std::optional<gauge::SeriesKeys>& wanted) {
  if (not wanted) {
    return std::vector{&offered.view().front()};
  }
  const auto missing =
      std::ranges::find_if(wanted->view(), [&](const gauge::SeriesKey& key) {
        return offered.find(key) == nullptr;
      });
  if (missing != wanted->view().end()) {
    return std::unexpected{*missing};
  }
  return core::to_vector(
      offered.view() |
      std::views::filter([&](const gauge::OfferedSeries& series) {
        return wanted->contains(series.key);
      }) |
      std::views::transform(
          [](const gauge::OfferedSeries& series) { return &series; }));
}

std::expected<GaugeColumns, NotOnDatum> columns_of(
    gauge::Answer answer, const gauge::OfferedSet& offered,
    std::optional<core::VerticalDatum> datum) {
  GaugeColumns out;
  for (const gauge::OfferedSeries& series : offered.view()) {
    const auto found = answer.find(series.key);
    if (found == answer.end()) {
      continue;
    }
    gauge::Answered& answered = found->second;
    const gauge::Zero* const zero = gauge::zero_of(answered, &series);
    core::TimeSeries values =
        std::move(answered.series).with_label(std::string{series.label.view()});
    if (datum and zero == nullptr) {
      out.without_datum.push_back(series.key);
    }
    if (not datum or zero == nullptr) {
      out.columns.push_back(std::move(values));
      continue;
    }
    auto shifted = gauge::on_datum(std::move(values), *zero, *datum);
    if (not shifted) {
      return std::unexpected{
          NotOnDatum{.series = series.key, .why = shifted.error()}};
    }
    out.gaps_before = std::max(out.gaps_before, shifted->gaps_before);
    out.columns.push_back(std::move(shifted->series));
  }
  return out;
}

bool has_samples(std::span<const core::TimeSeries> columns) {
  return std::ranges::any_of(
      columns, [](const core::TimeSeries& s) { return not s.times().empty(); });
}

}  // namespace mov::cli
