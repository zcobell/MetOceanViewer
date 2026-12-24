// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Stations, series and snapshots for the tests of mov/view/compare.hpp and
// mov/view/export.hpp.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::test::exports {

/// 2026-10-01 00:00 UTC.
inline const core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};

using Values = std::vector<std::optional<double>>;

/// What tells a test's series apart.
struct Kind {
  core::QuantityId quantity = core::Quantity::water_level;
  std::optional<core::Unit> unit = core::LengthUnit::meter;
  std::optional<core::VerticalDatum> datum = std::nullopt;
};

[[nodiscard]] inline core::SeriesMeta meta_of(const Kind& kind) {
  const core::SeriesMeta meta = core::SeriesMeta::make(
      {.quantity = kind.quantity, .label = {}, .unit = kind.unit});
  return kind.datum ? meta.assume_datum(*kind.datum).value() : meta;
}

/// `values` every hour from `first`; nullopt is Missing.
[[nodiscard]] inline core::TimeSeries hourly(const Kind& kind,
                                             const Values& values,
                                             core::Time first = t0) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (const std::optional<double>& v : values) {
    times.push_back(first +
                    std::chrono::hours{static_cast<int>(times.size())});
    samples.push_back(v ? core::Sample::of(*v).value()
                        : core::Sample{core::Missing{}});
  }
  return core::TimeSeries::make(std::move(times), std::move(samples),
                                meta_of(kind))
      .value();
}

[[nodiscard]] inline Kind observed_at(core::VerticalDatum datum) {
  return {.datum = datum};
}
[[nodiscard]] inline Kind predicted_at(core::VerticalDatum datum) {
  return {.quantity = core::Quantity::water_level_prediction, .datum = datum};
}
inline const Kind wave_height{.quantity = core::Quantity::wave_height};
inline const Kind discharge{.quantity = core::Quantity::discharge,
                            .unit = core::DischargeUnit::cubic_meter_per_second};

[[nodiscard]] inline core::QuantityId generic(std::string_view token,
                                              std::string_view name = "") {
  return core::GenericQuantity::parse({.token = token, .standard_name = name})
      .value();
}

[[nodiscard]] inline view::InputRole role_of(const core::TimeSeries& s) {
  const core::QuantityId& q = s.meta().quantity();
  if (q == core::QuantityId{core::Quantity::water_level}) {
    return view::InputRole::observed;
  }
  if (q == core::QuantityId{core::Quantity::water_level_prediction}) {
    return view::InputRole::predicted;
  }
  return view::InputRole::other;
}

/// The series as Details and compare show them, in metric units.
[[nodiscard]] inline std::shared_ptr<const view::DisplayedSeries> display_of(
    std::vector<core::TimeSeries> all) {
  std::vector<view::SeriesInput> inputs;
  for (core::TimeSeries& s : all) {
    const view::InputRole role = role_of(s);
    inputs.push_back({.series = std::move(s), .role = role});
  }
  return std::make_shared<const view::DisplayedSeries>(
      view::display_series(std::move(inputs), core::UnitSystem::metric));
}

[[nodiscard]] inline core::StationKey key(std::string id) {
  return core::StationKey::make(std::move(id)).value();
}

[[nodiscard]] inline core::FileStation file_station(std::string id,
                                                    std::string name) {
  return {.id = key(std::move(id)),
          .name = core::StationText::make(std::move(name)).value(),
          .location = core::Location::make({.lat = 30.0, .lon = -88.0}).value(),
          .native = std::nullopt,
          .source = std::nullopt};
}

/// Station `number` (from 0) of a file the user added.
[[nodiscard]] inline view::ExportStation project_station(
    std::string id, std::string name, std::uint32_t number = 0) {
  return {.ref = view::ProjectStationRef{.layer = view::LayerId{1},
                                         .station = number},
          .file = file_station(std::move(id), std::move(name))};
}

[[nodiscard]] inline view::ExportStation gauge(std::string id,
                                               std::string name) {
  const auto station = core::StationId<core::provider::Coops>::make(id).value();
  return {.ref = view::CatalogRef<core::provider::Coops>{.id = station},
          .file = file_station(std::move(id), std::move(name))};
}

/// The Details chart of `display`: the residual hidden, the window all of
/// October 1 to 3.
[[nodiscard]] inline view::StationSnapshot station_chart(
    view::ExportStation station,
    const std::shared_ptr<const view::DisplayedSeries>& display) {
  view::StationSnapshot chart{
      .station = std::move(station),
      .series = {},
      .window = core::TimeRange::make(t0, t0 + std::chrono::days{3}).value()};
  for (const view::ShownSeries& s : display->series) {
    chart.series.push_back(
        {.series = std::shared_ptr<const view::ShownSeries>{display, &s},
         .shown = s.visible()});
  }
  return chart;
}

[[nodiscard]] inline view::CompareMember member(
    view::ExportStation station, std::vector<core::TimeSeries> series,
    bool shown = true) {
  return {.station = std::move(station),
          .state = view::ReadyMember{.display = display_of(std::move(series)),
                                     .shown = shown}};
}

/// The members in slots A, B, ... (at most six).
[[nodiscard]] inline view::CompareSnapshot compare_chart(
    std::vector<view::CompareMember> members,
    view::Measure measure = view::Measure::observed) {
  view::CompareSnapshot chart{
      .measure = measure,
      .members = {},
      .window = core::TimeRange::make(t0, t0 + std::chrono::days{3}).value()};
  for (std::size_t i = 0; i < members.size(); ++i) {
    chart.members.at(i) = std::move(members[i]);
  }
  return chart;
}

}  // namespace mov::test::exports
