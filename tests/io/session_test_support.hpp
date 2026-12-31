// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Sessions for the tests, the fuzz targets and the measurement of the format
// (docs/session-format.md): one that has every member the format knows, and
// one that has none that may be absent.

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/session.hpp"
#include "mov/test/must.hpp"

namespace mov::test::session {

using core::Time;
using std::chrono::milliseconds;

/// 2026-10-01T00:00Z, as a session has it.
inline constexpr std::int64_t october_ms = 1'790'812'800'000;

[[nodiscard]] inline Time at(std::int64_t minutes) {
  return Time{milliseconds{october_ms} + std::chrono::minutes{minutes}};
}
[[nodiscard]] inline core::StationText text(std::string_view s) {
  return core::StationText::make(std::string{s}).value();
}
[[nodiscard]] inline core::Location location(double lat, double lon) {
  return core::Location::make({.lat = lat, .lon = lon}).value();
}
[[nodiscard]] inline core::Length meters(double m) {
  return core::Length::in(m, core::LengthUnit::meter);
}
[[nodiscard]] inline core::TimeRange minutes(std::int64_t from,
                                             std::int64_t to) {
  return core::TimeRange::make(at(from), at(to)).value();
}
[[nodiscard]] inline core::QueryRange between(std::int64_t from,
                                              std::int64_t to) {
  return core::Between{.range = minutes(from, to)};
}
/// Station `station` of layer `layer`.
[[nodiscard]] constexpr io::LayerStation place(std::size_t layer,
                                               std::size_t station) {
  return {.layer = io::LayerIndex{layer},
          .station = core::StationIndex{station}};
}
/// `range`, asked when it was `from` to `to`.
[[nodiscard]] inline core::ResolvedRange resolved(const core::QueryRange& range,
                                                  std::int64_t from,
                                                  std::int64_t to) {
  return core::ResolvedRange::make(range, minutes(from, to)).value();
}
[[nodiscard]] inline core::QueryRange latest(milliseconds span) {
  return core::Latest{.span = must(core::WindowSpan::make(span))};
}
template <core::Provider P>
[[nodiscard]] core::StationId<P> id(std::string_view s) {
  return core::StationId<P>::make(std::string{s}).value();
}

[[nodiscard]] inline core::SeriesMeta meta(
    const core::QuantityId& quantity, std::string_view label = {},
    std::optional<std::string_view> unit = std::nullopt,
    std::optional<core::VerticalDatum> datum = std::nullopt) {
  auto made = core::SeriesMeta::make(
      {.quantity = quantity,
       .label = std::string{label},
       .unit = unit ? core::parse_unit(*unit) : std::nullopt});
  return datum ? made.assume_datum(*datum).value() : made;
}

[[nodiscard]] inline core::FileStation file_station(std::string_view key,
                                                    std::string_view name) {
  return core::FileStation{
      .id = core::StationKey::make(std::string{key}).value(),
      .name = text(name),
      .location = location(29.5, -90.25),
      .native = std::nullopt,
      .source = std::nullopt};
}

/// Two stations of three columns: one axis with a gap, and none; a value, a
/// missing one, a dry one, and the values whose text is easily lost.
[[nodiscard]] inline core::StationTable table() {
  using core::Column;
  using core::Dry;
  using core::finite_or_missing;
  auto first = file_station("8761724", "Grand Isle, \"LA\" \xC3\xA9");
  first.native = core::NativePoint::make({.x = 500'000.25, .y = -1.0},
                                         core::Epsg::make(26915).value())
                     .value();
  first.source = core::DataSource::noaa_coops;
  return core::StationTable::make(
             {core::Variable{
                  .meta = meta(core::Quantity::water_level, "Water level", "m",
                               core::VerticalDatum::navd88),
                  .per_station = {Column{finite_or_missing(-0.0),
                                         finite_or_missing(5e-324), Dry{},
                                         core::Sample{}},
                                  Column{}}},
              core::Variable{
                  .meta = meta(must(core::GenericQuantity::parse(
                                   {.token = "salt",
                                    .standard_name = "sea_water_salt"})),
                               "", "1"),
                  .per_station =
                      {Column{finite_or_missing(0.1),
                              finite_or_missing(1.7976931348623157e308),
                              finite_or_missing(-3.0), finite_or_missing(1e21)},
                       Column{}}},
              core::Variable{.meta = meta(core::QuantityId{}),
                             .per_station = {Column(4), Column{}}}},
             {{at(0), at(6), at(12), at(60)}, {}},
             {core::StationRow{.station = std::move(first), .axis = 0},
              core::StationRow{.station = file_station("b", ""), .axis = 1}})
      .value();
}

[[nodiscard]] inline std::vector<core::HighWaterMark> marks() {
  return {core::HighWaterMark{.location = location(29.0, -90.0),
                              .ground = meters(1.5),
                              .observed = meters(3.25),
                              .modeled = core::Wet{.elevation = meters(3.0)}},
          core::HighWaterMark{.location = location(-0.0, 180.0),
                              .ground = meters(-2.0),
                              .observed = meters(0.1),
                              .modeled = core::Dry{}}};
}

/// `fields` as the settings of a layer with `table`, which they fit.
[[nodiscard]] inline core::SeriesSettings settings_of(
    const core::StationTable& table, core::SeriesSettings::Fields fields) {
  return core::SeriesSettings::make(table.schema(), std::move(fields)).value();
}

[[nodiscard]] inline io::SessionLayer station_layer(std::string_view name,
                                                    core::StationTable data) {
  core::SeriesSettings settings = core::SeriesSettings::as_read(data.schema());
  return io::SessionLayer{
      .name = text(name),
      .source = text("fort.61.nc"),
      .shown = true,
      .data = io::SessionStations{
          .kind = io::FileType::adcirc_netcdf,
          .role = io::SessionRole::model,
          .color = io::PaletteColor{.slot = 2},
          .settings = std::move(settings),
          .table = core::Shared<core::StationTable>{std::move(data)}}};
}
[[nodiscard]] inline io::SessionLayer mark_layer(std::string_view name) {
  return io::SessionLayer{
      .name = text(name),
      .source = text("marks.csv"),
      .shown = true,
      .data = io::SessionMarks{
          .unit = core::MarkUnit::meter,
          .classes = core::ErrorClasses::meters_default(),
          .intercept = core::Intercept::free,
          .marks = core::Shared<std::vector<core::HighWaterMark>>{marks()}}};
}

/// Nothing that may be absent.
[[nodiscard]] inline io::SessionFile smallest() {
  return io::SessionFile{
      .application = text("5.0.0"),
      .saved =
          std::chrono::sys_seconds{std::chrono::seconds{october_ms / 1000}},
      .display = {.units = core::UnitSystem::metric, .zone = text("utc")},
      .work = {.pairing = {.tolerance = meters(1000.0)}},
      .view = {.camera = {.center = location(29.5, -90.0), .zoom = 7.5},
               .range = latest(std::chrono::days{3}),
               .comparing = false}};
}

/// A layer of each kind with every setting, everything that names a layer or a
/// station, and an answer of each network.
[[nodiscard]] inline io::SessionFile full() {
  using core::provider::Coops;
  using core::provider::Ndbc;
  using core::provider::Usgs;
  namespace coops = core::coops;
  namespace usgs = core::usgs;

  auto run = station_layer("Ike, run 3", table());
  {
    auto& data = std::get<io::SessionStations>(run.data);
    data.line = io::LineStyle::long_dashes;
    data.settings = settings_of(
        *data.table,
        {.later = -std::chrono::hours{6},
         .columns = {
             {.shift = core::Rebase{.from = core::VerticalDatum::navd88,
                                    .by = meters(0.11),
                                    .onto = core::VerticalDatum::msl}},
             {.shift = core::PlainOffset{.by = 273.15,
                                         .unit = core::parse_unit("1")}},
             {.stated = {.quantity = core::Quantity::water_level_prediction,
                         .unit = core::parse_unit("ft"),
                         .datum = core::VerticalDatum::msl},
              .scale = 1.05,
              .shift = core::Raise{.by = meters(-0.5)}}}});
  }
  auto observed = station_layer("Gauges", table());
  observed.source = text("gauges.imeds");
  observed.shown = false;
  {
    auto& data = std::get<io::SessionStations>(observed.data);
    data.kind = io::FileType::imeds;
    data.role = io::SessionRole::observations;
    data.color = io::RgbColor{.red = 0, .green = 128, .blue = 255};
  }
  auto high_water = mark_layer("Marks");
  {
    auto& data = std::get<io::SessionMarks>(high_water.data);
    data.unit = core::MarkUnit::foot;
    data.classes = core::ErrorClasses::feet_default();
    data.intercept = core::Intercept::through_origin;
    data.band = core::MarkBand::two;
  }

  const io::CoopsStation grand_isle{
      .id = id<Coops>("8761724"),
      .pick = io::CoopsPick{
          .product =
              coops::ObservedLevel{.series = coops::Observed::six_minute},
          .datum = coops::Datum::navd88,
          .datum_by = io::DatumPickedBy::follows_run}};
  const auto gage_height = usgs::ParameterCode::make("00065").value();
  const usgs::ByParameter at_lock{
      .parameter = gage_height,
      .sublocation = usgs::Sublocation::make("Lock").value()};
  const io::UsgsStation baton_rouge{
      .id = id<Usgs>("USGS-07374000"),
      .pick =
          io::UsgsPick{.series = at_lock, .datum_by = io::DatumPickedBy::user}};
  const io::NdbcStation buoy{.id = id<Ndbc>("42040"),
                             .column = core::Quantity::wave_height};

  const auto series = [](const core::SeriesMeta& of) {
    return core::Shared<core::TimeSeries>{
        core::TimeSeries::make(
            {at(0), at(6), at(12), at(60)},
            {core::finite_or_missing(1.25), core::Sample{},
             core::finite_or_missing(-0.5), core::finite_or_missing(2.0)},
            of)
            .value()};
  };

  io::SessionFile session = smallest();
  session.display = {.units = core::UnitSystem::english,
                     .zone = text("America/Chicago")};
  session.work.layers = {std::move(run), std::move(observed),
                         std::move(high_water)};
  session.work.types = {{"noaa_coops", false}, {"some_later_one", true}};
  session.work.pairing.manual = {{place(0, 0), id<Coops>("8761724")},
                                 {place(0, 1), place(1, 0)},
                                 {place(1, 0), std::nullopt}};
  // Named, and not a temporary: GCC 14 warns at -O3 of the empty member's
  // station, which nobody reads.
  const io::SessionCompare compare{
      .range = resolved(latest(std::chrono::hours{1}), 0, 60),
      .measure = io::ModelMinusObserved{.layer = io::LayerIndex{0}},
      .members = {io::ComparedStation{.station = grand_isle, .shown = true},
                  std::nullopt,
                  io::ComparedStation{.station = baton_rouge, .shown = false},
                  io::ComparedStation{.station = buoy, .shown = true},
                  io::ComparedStation{.station = place(1, 1), .shown = true}}};
  session.work.compare = compare;
  session.view.range = between(-60, 60);
  session.view.selected = io::StationPick{grand_isle};
  session.view.window = minutes(5, 25);
  session.view.highlighted = 2;
  session.view.picked_datum = coops::Datum::mllw;
  session.view.comparing = true;
  session.answers = {
      io::SessionAnswer{
          .range = resolved(between(0, 60), 0, 60),
          .station = io::CoopsAnswer{.id = grand_isle.id,
                                     .pick = must(grand_isle.pick)},
          .fetched = at(61),
          .name = text("Grand Isle"),
          .location = location(29.2633, -89.9567),
          .series = {{.role = io::AnswerRole::observed,
                      .series =
                          series(meta(core::Quantity::water_level, "Observed",
                                      "m", core::VerticalDatum::navd88))},
                     {.role = io::AnswerRole::predicted,
                      .series =
                          series(meta(core::Quantity::water_level, "", "m"))}}},
      io::SessionAnswer{
          .range = resolved(latest(std::chrono::hours{1}), 0, 60),
          .station =
              io::UsgsAnswer{
                  .id = baton_rouge.id,
                  .series = at_lock,
                  .site = usgs::SeriesSet::make(
                              {usgs::SeriesInfo{
                                  .id = usgs::TimeSeriesId::make(
                                            std::string(32, 'a'))
                                            .value(),
                                  .parameter = gage_height,
                                  .statistic =
                                      usgs::StatisticId::instantaneous(),
                                  .parameter_name = "Gage height",
                                  .primary = true,
                                  .unit = core::parse_unit("ft"),
                                  .validity = core::ValidRange::make(
                                                  {.first = std::nullopt,
                                                   .last = std::nullopt})
                                                  .value()}})
                              .value()},
          .fetched = at(61),
          .name = text(""),
          .location = location(30.4456, -91.1917),
          .series = {{.role = io::AnswerRole::other,
                      .series = series(meta(core::QuantityId{}))}}},
      io::SessionAnswer{.range = resolved(latest(std::chrono::days{45}), 0,
                                          std::int64_t{45} * 24 * 60),
                        .station = buoy,
                        .fetched = at(61),
                        .name = text("Buoy"),
                        .location = location(29.2, -88.2)}};
  return session;
}

/// The example of docs/session-format.md section 11.
[[nodiscard]] inline io::SessionFile worked_example() {
  using core::provider::Coops;
  const auto level = [](std::optional<double> v) {
    return v ? core::finite_or_missing(*v) : core::Sample{core::Dry{}};
  };
  const core::TimeAxis times{at(0), at(6), at(12)};
  auto run = station_layer(
      "Ike, run 3",
      core::StationTable::make(
          {core::Variable{
              .meta = meta(core::Quantity::water_level, "", "m",
                           core::VerticalDatum::msl),
              .per_station = {{level(std::nullopt), level(0.25), level(0.5)}}}},
          {times},
          {core::StationRow{.station = file_station("8761724", "Grand Isle"),
                            .axis = 0}})
          .value());
  {
    auto& data = std::get<io::SessionStations>(run.data);
    data.settings = settings_of(
        *data.table, {.columns = {{.shift = core::Rebase{
                                       .from = core::VerticalDatum::msl,
                                       .by = meters(0.11),
                                       .onto = core::VerticalDatum::navd88}}}});
  }

  const io::CoopsStation grand_isle{
      .id = id<Coops>("8761724"),
      .pick =
          io::CoopsPick{.product =
                            core::coops::ObservedLevel{
                                .series = core::coops::Observed::six_minute},
                        .datum = core::coops::Datum::navd88,
                        .datum_by = io::DatumPickedBy::follows_run}};
  io::SessionFile session = smallest();
  session.work.layers = {std::move(run), mark_layer("Marks")};
  session.work.types = {{"ndbc", false}};
  session.work.pairing.manual = {{place(0, 0), id<Coops>("8761724")}};
  session.work.compare = io::SessionCompare{
      .range = resolved(between(0, 12), 0, 12),
      .measure = io::ModelMinusObserved{.layer = io::LayerIndex{0}},
      .members = {io::ComparedStation{.station = grand_isle, .shown = true}}};
  session.view.comparing = true;
  session.answers = {io::SessionAnswer{
      .range = resolved(between(0, 12), 0, 12),
      .station =
          io::CoopsAnswer{.id = grand_isle.id, .pick = must(grand_isle.pick)},
      .fetched = at(20),
      .name = text("Grand Isle"),
      .location = location(29.2633, -89.9567),
      .series = {{.role = io::AnswerRole::observed,
                  .series = core::Shared<core::TimeSeries>{
                      core::TimeSeries::make(
                          times,
                          {core::finite_or_missing(0.31), core::Sample{},
                           core::finite_or_missing(0.62)},
                          meta(core::Quantity::water_level, "", "m",
                               core::VerticalDatum::navd88))
                          .value()}}}}};
  return session;
}

}  // namespace mov::test::session
