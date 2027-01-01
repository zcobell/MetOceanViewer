// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/session.hpp"
#include "mov/test/must.hpp"
#include "session_test_support.hpp"
#include "session_text.hpp"

namespace mov::test::made {

namespace make = mov::test::session;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using io::SessionFile;

/// Makes sessions up. Most of them can be written, but not all: the places and
/// combinations that check_session looks at are drawn without a look.
class Maker {
 public:
  explicit Maker(std::uint64_t seed) : random_{seed} {}

 private:
  // 0 to `most`.
  std::size_t up_to(std::size_t most) { return random_() % (most + 1); }
  bool chance() { return up_to(1) == 1; }
  template <class F>
  auto maybe(F f) -> std::optional<decltype(f())> {
    return chance() ? std::optional{f()} : std::nullopt;
  }
  template <std::ranges::random_access_range R>
  auto pick(const R& of) {
    return *std::next(
        std::ranges::begin(of),
        static_cast<std::ptrdiff_t>(up_to(std::ranges::size(of) - 1)));
  }
  template <class F>
  auto several(std::size_t most, F f) -> std::vector<decltype(f())> {
    std::vector<decltype(f())> made;
    std::ranges::generate_n(std::back_inserter(made),
                            static_cast<std::ptrdiff_t>(up_to(most)), f);
    return made;
  }

  // Any double that is a number, among them those with an odd text.
  double number() {
    const auto any = std::bit_cast<double>(random_());
    return chance() and std::isfinite(any)
               ? any
               : pick(std::array{0.0, -0.0, 5e-324, 1e21, -1e-7, 0.1,
                                 1.7976931348623157e308, 123456789.0});
  }
  double small_number() {
    return static_cast<double>(static_cast<std::int64_t>(up_to(20'000)) -
                               10'000) /
           64.0;
  }
  std::string words() {
    return pick(std::array{"", "a", "Grand Isle, \"LA\"", "\xC3\xA9\t\\ /",
                           "\x01 \xF0\x9F\x8C\x8A", "utc"});
  }
  core::StationText text() { return make::text(words()); }

  core::TimeRange bounds() {
    const auto from = static_cast<std::int64_t>(up_to(1000));
    return make::minutes(from,
                         from + 1 + static_cast<std::int64_t>(up_to(1000)));
  }
  core::QueryRange range() {
    return chance() ? core::QueryRange{core::Between{.range = bounds()}}
                    : make::latest(std::chrono::minutes{1 + up_to(9000)});
  }
  core::ResolvedRange resolved() {
    const core::TimeRange at = bounds();
    return chance() ? core::ResolvedRange::make(core::Between{.range = at}, at)
                          .value()
                    : core::ResolvedRange::make(
                          make::latest(at.end() - at.begin()), at)
                          .value();
  }

  // Instants that `range` can have been, from `was` on.
  static core::TimeRange instants_of(const core::QueryRange& range,
                                     const core::TimeRange& was) {
    return std::visit(
        core::Overloaded{
            [&was](const core::Latest& latest) {
              return core::TimeRange::make(was.begin(),
                                           was.begin() + latest.span.duration())
                  .value();
            },
            [](const core::Between& between) { return between.range; }},
        range);
  }

  core::TimeAxis axis() {
    core::TimeAxis times;
    core::Time last = make::at(0);
    // Some at a step, some not.
    std::ranges::generate_n(
        std::back_inserter(times), static_cast<std::ptrdiff_t>(up_to(12)), [&] {
          last += std::chrono::milliseconds{chance() ? 360'000 : 1 + up_to(9)};
          return last;
        });
    return times;
  }
  core::Column column(std::size_t size) {
    core::Column samples;
    std::ranges::generate_n(
        std::back_inserter(samples), static_cast<std::ptrdiff_t>(size), [&] {
          return pick(std::array{core::finite_or_missing(number()),
                                 core::finite_or_missing(small_number()),
                                 core::Sample{}, core::Sample{core::Dry{}},
                                 core::Sample{core::Dry{}}});
        });
    return samples;
  }
  core::SeriesMeta meta(std::size_t column) {
    const std::array known{core::Quantity::water_level,
                           core::Quantity::wind_speed,
                           core::Quantity::discharge};
    return column < known.size()
               ? make::meta(
                     known.at(column), words(),
                     maybe([this] { return pick(std::array{"m", "ft"}); }),
                     column == 0 ? maybe([this] {
                       return pick(
                           core::Enumerators<core::VerticalDatum>::values);
                     })
                                 : std::nullopt)
           : column == known.size() and chance()
               ? make::meta(core::QuantityId{})
               : make::meta(must(core::GenericQuantity::parse(
                     {.token = std::format("own_{}", column),
                      .standard_name = chance() ? "sea_ice_area" : ""})));
  }

  core::StationTable table() {
    const auto axes = several(3, [this] { return axis(); });
    std::vector<core::StationRow> rows;
    if (not axes.empty()) {
      std::ranges::transform(
          std::views::iota(std::size_t{0}, up_to(4)), std::back_inserter(rows),
          [&](std::size_t i) {
            return core::StationRow{
                .station = make::file_station(std::format("s{}", i), words()),
                .axis = up_to(axes.size() - 1)};
          });
    }
    const auto variables = core::to_vector(
        std::views::iota(std::size_t{0}, 1 + up_to(4)) |
        std::views::transform([&](std::size_t k) {
          return core::Variable{
              .meta = meta(k),
              .per_station = core::to_vector(
                  rows | std::views::transform([&](const core::StationRow& r) {
                    return column(axes[r.axis].size());
                  }))};
        }));
    return core::StationTable::make(variables, axes, rows).value();
  }
  // What the user can state of a column: only what the file does not say.
  core::ColumnStatement statement(const core::SeriesMeta& meta) {
    const core::ColumnFields fields = core::fields_of(meta, {});
    const auto open = [this](core::FileSays says, auto made) {
      return says == core::FileSays::open ? maybe(made) : std::nullopt;
    };
    return core::without_misfits(
        meta, {.quantity = open(fields.quantity,
                                [this] {
                                  return pick(std::array{
                                      core::Quantity::water_level_prediction,
                                      core::Quantity::difference});
                                }),
               .unit = open(fields.unit,
                            [this] {
                              return must(core::parse_unit(
                                  pick(std::array{"m", "ft", "knot", "K"})));
                            }),
               .datum = open(fields.datum, [this] { return datum(); })});
  }
  // One that is the same at every station.
  core::VerticalDatum datum() {
    return pick(std::array{core::VerticalDatum::navd88,
                           core::VerticalDatum::msl,
                           core::VerticalDatum::mllw});
  }
  // How a series of `meta`, once stated, can be moved.
  core::ColumnShift shift(const core::SeriesMeta& meta) {
    if (not core::is_height(meta)) {
      return core::PlainOffset{.by = number(), .unit = meta.unit()};
    }
    const core::Length by = make::meters(small_number());
    const core::VerticalDatum onto = datum();
    const auto from = meta.datum();
    if (from and *from != onto and core::comparable_across_stations(*from) and
        chance()) {
      return core::Rebase{.from = *from, .by = by, .onto = onto};
    }
    return core::Raise{.by = by};
  }
  core::SeriesSettings settings(std::span<const core::SeriesMeta> schema) {
    return core::SeriesSettings::make(
               schema,
               {.later = std::chrono::milliseconds{up_to(9000)},
                .columns = core::to_vector(
                    schema |
                    std::views::transform([this](const core::SeriesMeta& meta) {
                      const core::ColumnStatement stated = statement(meta);
                      return core::ColumnSettings{
                          .stated = stated,
                          .shift = maybe([&] {
                            return shift(core::stated_meta(meta, stated));
                          })};
                    }))})
        .value();
  }
  io::SessionLayer layer() {
    if (up_to(3) == 0) {
      io::SessionLayer marks = make::mark_layer("Marks");
      std::get<io::SessionMarks>(marks.data).band = maybe([this] {
        return pick(std::array{core::MarkBand::one, core::MarkBand::three});
      });
      return marks;
    }
    io::SessionLayer made = make::station_layer(words(), table());
    made.shown = chance();
    auto& data = std::get<io::SessionStations>(made.data);
    // One of them is no station file.
    data.kind = maybe([this] {
      return up_to(9) == 0 ? io::FileType::hwm_csv
                           : pick(io::detail::session::station_kinds);
    });
    data.role =
        pick(std::array{io::SessionRole::model, io::SessionRole::observations});
    data.line =
        pick(std::array{io::LineStyle::solid, io::LineStyle::long_dashes,
                        io::LineStyle::dotted});
    data.settings = settings(data.table->schema());
    return made;
  }

  // A station of a layer; now and then, or where there is none, any place.
  io::LayerStation place(const SessionFile& s) {
    std::vector<io::LayerStation> there;
    for (const std::size_t l :
         std::views::iota(std::size_t{0}, s.work.layers.size())) {
      const auto* const layer =
          std::get_if<io::SessionStations>(&s.work.layers[l].data);
      std::ranges::transform(
          std::views::iota(std::size_t{0},
                           layer != nullptr ? layer->table->size() : 0),
          std::back_inserter(there),
          [l](std::size_t i) { return make::place(l, i); });
    }
    return there.empty() or up_to(19) == 0
               ? make::place(up_to(s.work.layers.size()), up_to(2))
               : pick(there);
  }
  io::CoopsPick coops_pick() {
    return {.product = must(pick(io::detail::session::every_product)),
            .datum = pick(core::coops::every_datum),
            .datum_by = pick(std::array{io::DatumPickedBy::by_default,
                                        io::DatumPickedBy::follows_run,
                                        io::DatumPickedBy::user})};
  }
  core::usgs::ByParameter usgs_series() {
    return {.parameter = core::usgs::ParameterCode::make("00065").value(),
            .sublocation = maybe(
                [] { return core::usgs::Sublocation::make("Lock").value(); })};
  }
  io::NdbcStation buoy() {
    return {.id = make::id<Ndbc>(std::format("4200{}", up_to(5))),
            .column = maybe([] { return core::Quantity::wave_height; })};
  }
  io::StationPick station(const SessionFile& s) {
    switch (up_to(3)) {
      case 0:
        return io::CoopsStation{
            .id = make::id<Coops>(std::format("876172{}", up_to(5))),
            .pick = maybe([this] { return coops_pick(); })};
      case 1:
        return io::UsgsStation{
            .id = make::id<Usgs>(std::format("USGS-0737400{}", up_to(5))),
            .pick = maybe([this] {
              return io::UsgsPick{
                  .series = usgs_series(),
                  .datum_by = chance() ? io::DatumPickedBy::user
                                       : io::DatumPickedBy::by_default};
            })};
      case 2:
        return buoy();
      default:
        return place(s);
    }
  }
  io::SessionCompare compare(const SessionFile& s) {
    const io::LayerIndex layer = place(s).layer;
    io::SessionCompare made{
        .range = range(),
        .measure = pick(std::array{
            io::SessionMeasure{io::SeriesMeasure::observed},
            io::SessionMeasure{io::SeriesMeasure::residual},
            io::SessionMeasure{io::ModelMinusObserved{.layer = layer}}})};
    std::ranges::generate(made.members, [&] {
      return maybe([&] {
        return io::ComparedStation{.station = station(s), .shown = chance()};
      });
    });
    return made;
  }
  std::variant<io::StationPick, io::LayerMark> selected(const SessionFile& s) {
    const auto marks =
        std::ranges::find_if(s.work.layers, [](const io::SessionLayer& layer) {
          return std::holds_alternative<io::SessionMarks>(layer.data);
        });
    if (marks == s.work.layers.end() or chance()) {
      return station(s);
    }
    return io::LayerMark{.layer = io::LayerIndex{static_cast<std::size_t>(
                             marks - s.work.layers.begin())},
                         .mark = up_to(2)};
  }

  io::SessionAnswer answer() {
    const auto network = [this]() -> io::AnsweredStation {
      switch (up_to(2)) {
        case 0:
          return io::CoopsAnswer{.id = make::id<Coops>("8761724"),
                                 .pick = coops_pick()};
        case 1:
          // As the fixture has it: a site's series.
          return make::full().answers.at(1).station;
        default:
          return buoy();
      }
    };
    return io::SessionAnswer{
        .range = resolved(),
        .station = network(),
        .fetched = make::at(static_cast<std::int64_t>(up_to(9000))),
        .name = text(),
        .location = make::location(small_number() / 4.0, small_number()),
        .series = several(3, [this] {
          const core::TimeAxis times = axis();
          return io::AnswerSeries{
              .role = pick(std::array{io::AnswerRole::observed,
                                      io::AnswerRole::predicted,
                                      io::AnswerRole::other}),
              .series = core::Shared<core::TimeSeries>{
                  core::TimeSeries::make(times, column(times.size()),
                                         meta(up_to(3)))
                      .value()}};
        })};
  }

 public:
  SessionFile session() {
    SessionFile s = make::smallest();
    s.application = text();
    s.display = {.units = maybe([this] {
                   return pick(std::array{core::UnitSystem::metric,
                                          core::UnitSystem::english});
                 }),
                 .zone = text()};
    s.work.layers = several(4, [this] { return layer(); });
    for (const std::size_t i : std::views::iota(std::size_t{0}, up_to(3))) {
      s.work.types.emplace(std::format("type {}", i), chance());
    }
    s.work.pairing.tolerance = maybe([this] {
      return static_cast<std::int32_t>(
          1 + up_to(std::size_t{io::session_limits::tolerance}));
    });
    for ([[maybe_unused]] const std::size_t i :
         std::views::iota(std::size_t{0}, up_to(3))) {
      s.work.pairing.manual.insert_or_assign(
          place(s), maybe([&] { return io::station_of(station(s)); }));
    }
    // Any layer: check_session refuses those that are no runs.
    if (not s.work.layers.empty() and chance()) {
      s.work.pairing.against_tide = {
          io::LayerIndex{up_to(s.work.layers.size() - 1)}};
    }
    s.work.compare = maybe([&] { return compare(s); });
    s.view.range = maybe([this] { return range(); });
    s.view.selected = maybe([&] { return selected(s); });
    s.view.window = maybe([this] { return bounds(); });
    s.view.picked_datum =
        maybe([this] { return pick(core::coops::every_datum); });
    if (s.work.compare) {
      const auto& members = s.work.compare->members;
      const auto taken = std::ranges::find_if(
          members, [](const auto& member) { return member.has_value(); });
      const core::TimeRange was = bounds();
      s.view.compare = io::CompareLook{
          .at = maybe([&] { return instants_of(s.work.compare->range, was); }),
          .highlighted = maybe([&] {
            return static_cast<std::size_t>(taken - members.begin());
          }),
          .comparing = chance()};
    }
    s.answers = several(3, [this] { return answer(); });
    return s;
  }

 private:
  std::mt19937_64 random_;
};

}  // namespace mov::test::made
