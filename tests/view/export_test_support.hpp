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
#include <ranges>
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
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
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
  std::string label = {};
};

[[nodiscard]] inline core::SeriesMeta meta_of(const Kind& kind) {
  const core::SeriesMeta meta = core::SeriesMeta::make(
      {.quantity = kind.quantity, .label = kind.label, .unit = kind.unit});
  return kind.datum ? meta.assume_datum(*kind.datum).value() : meta;
}

/// `samples` every hour from `first`.
[[nodiscard]] inline core::TimeSeries hourly_samples(
    const Kind& kind, std::vector<core::Sample> samples,
    core::Time first = t0) {
  core::TimeAxis times;
  while (times.size() < samples.size()) {
    times.push_back(first + std::chrono::hours{static_cast<int>(times.size())});
  }
  return core::TimeSeries::make(std::move(times), std::move(samples),
                                meta_of(kind))
      .value();
}

[[nodiscard]] inline core::Sample sample(std::optional<double> value) {
  return value ? mov::test::must(core::Sample::of(*value))
               : core::Sample{core::Missing{}};
}

/// `values` every hour from `first`; nullopt is Missing.
[[nodiscard]] inline core::TimeSeries hourly(const Kind& kind,
                                             const Values& values,
                                             core::Time first = t0) {
  std::vector<core::Sample> samples;
  samples.reserve(values.size());
  for (const std::optional<double>& v : values) {
    samples.push_back(sample(v));
  }
  return hourly_samples(kind, std::move(samples), first);
}

[[nodiscard]] inline Kind observed_at(core::VerticalDatum datum) {
  return {.datum = datum};
}
[[nodiscard]] inline Kind predicted_at(core::VerticalDatum datum) {
  return {.quantity = core::Quantity::water_level_prediction, .datum = datum};
}
inline const Kind wave_height{.quantity = core::Quantity::wave_height};
inline const Kind discharge{
    .quantity = core::Quantity::discharge,
    .unit = core::DischargeUnit::cubic_meter_per_second};

[[nodiscard]] inline core::QuantityId generic(std::string_view token,
                                              std::string_view name = "") {
  return mov::test::must(
      core::GenericQuantity::parse({.token = token, .standard_name = name}));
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

/// The series as Details and compare show them, in metric units; all with
/// `role`, else each with its quantity's.
[[nodiscard]] inline std::shared_ptr<const view::DisplayedSeries> display_of(
    std::vector<core::TimeSeries> all,
    std::optional<view::InputRole> one_role = std::nullopt) {
  std::vector<view::SeriesInput> inputs;
  for (core::TimeSeries& s : all) {
    const view::InputRole role = one_role.value_or(role_of(s));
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

[[nodiscard]] inline view::NamedStation named(std::string id,
                                              std::string name) {
  core::FileStation file = file_station(std::move(id), std::move(name));
  return {.id = std::move(file.id), .name = std::move(file.name)};
}

/// Station `number` (from 0) of a file the user added.
[[nodiscard]] inline view::ExportStation project_station(
    std::string id, std::string name, std::uint32_t number = 0) {
  return {view::ProjectStationRef{.layer = view::LayerId{1}, .station = number},
          file_station(std::move(id), std::move(name))};
}

/// The first station of a layer `number` that the user calls `layer`.
[[nodiscard]] inline view::ExportStation run_station(std::uint32_t number,
                                                     std::string layer,
                                                     std::string id,
                                                     std::string name) {
  return {view::ProjectStationRef{.layer = view::LayerId{number}, .station = 0},
          file_station(std::move(id), std::move(name)),
          core::StationText::make(std::move(layer)).value()};
}

using CoopsRef = view::CatalogRef<core::provider::Coops>;

[[nodiscard]] inline CoopsRef coops_ref(std::string_view id) {
  return {.id = core::StationId<core::provider::Coops>::make(id).value()};
}

[[nodiscard]] inline view::ExportStation gauge(const std::string& id,
                                               std::string name) {
  const core::FileStation file = file_station(id, std::move(name));
  return view::ExportStation{
      core::GaugeStation<core::provider::Coops>{.id = coops_ref(id).id,
                                                .name = file.name,
                                                .location = file.location,
                                                .validity = {}}};
}

/// A gauge its catalog does not hold: no name and no position.
[[nodiscard]] inline view::ExportStation unlisted_gauge(std::string_view id) {
  return view::ExportStation{coops_ref(id)};
}

/// The station as a file's table has it.
[[nodiscard]] inline core::FileStation in_a_file(
    const view::ExportStation& station) {
  const view::StationPlace place = mov::test::must(station.place());
  return {.id = station.named().id,
          .name = station.named().name,
          .location = place.location,
          .native = place.native,
          .source = station.source()};
}

/// The series of `station` in the Details chart, each as it is shown at first.
[[nodiscard]] inline std::vector<view::ChartedSeries> charted(
    const view::ExportStation& station,
    const std::shared_ptr<const view::DisplayedSeries>& display) {
  return core::to_vector(
      display->series | std::views::transform([&](const view::ShownSeries& s) {
        return view::ChartedSeries{
            .station = station,
            .series = std::shared_ptr<const view::ShownSeries>{display, &s},
            .shown = s.visible()};
      }));
}

/// The Details chart of `display`: the residual hidden, the window all of
/// October 1 to 3.
[[nodiscard]] inline view::DetailsSnapshot station_chart(
    const view::ExportStation& station,
    const std::shared_ptr<const view::DisplayedSeries>& display) {
  return {
      .series = charted(station, display),
      .window = core::TimeRange::make(t0, t0 + std::chrono::days{3}).value()};
}

[[nodiscard]] inline view::CompareMember member(
    view::ExportStation station, std::vector<core::TimeSeries> series,
    bool shown = true) {
  return {.state = view::ReadyMember{.station = std::move(station),
                                     .display = display_of(std::move(series))},
          .shown = shown};
}

[[nodiscard]] inline view::CompareMember waiting(view::NamedStation station,
                                                 view::NotReady why,
                                                 bool shown = true) {
  return {
      .state = view::WaitingMember{.station = std::move(station), .why = why},
      .shown = shown};
}

/// The members in slots A, B, ... (at most six).
[[nodiscard]] inline view::CompareSnapshot compare_chart(
    std::vector<view::CompareMember> members,
    view::Measure measure = view::SeriesMeasure::observed) {
  view::CompareSnapshot chart{
      .measure = measure,
      .members = {},
      .span = std::nullopt,
      .window = core::TimeRange::make(t0, t0 + std::chrono::days{3}).value()};
  for (std::size_t i = 0; i < members.size(); ++i) {
    chart.members.at(i) = std::move(members[i]);
  }
  return chart;
}

}  // namespace mov::test::exports
