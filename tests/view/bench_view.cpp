// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmarks ([.][benchmark]; docs/gui-design.md section 8): a
// payload build per station snapshot (the GeoJSON, the index and the
// tables, on the pool at startup and after each refresh), a pick over
// the three provider layers at the snapshots' sizes, and a search at 40,000
// keys (section 4.8), and PlotSeries::make and display_series over a
// one-minute year (docs/chart-design.md section 5.1). Run in a Release build:
//
//   build/release/tests/view/mov_view_tests "[benchmark]"

#include <algorithm>
#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/search.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/type_visibility.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;

io::StationCatalog snapshot(const char* provider) {
  return mov::test::view::snapshot_file(
      std::filesystem::path{MOV_TEST_REPO_DIR} / "data" / "stations" /
      (std::string{provider} + ".json.gz"));
}

view::StationPayload payload_of(const io::StationCatalog& catalog) {
  return std::visit(
      [](const auto& c) { return view::build_station_payload(c).payload; },
      catalog);
}

/// The four catalog layers over the three payloads, the default types
/// shown.
std::array<view::PickLayer, 4> provider_layers(
    const view::StationPayload& coops, const view::StationPayload& usgs,
    const view::StationPayload& ndbc) {
  const auto layer = [](const view::StationPayload& p, view::CatalogLayer l) {
    return view::PickLayer{view::CatalogPickLayer{
        .payload = p, .shown = view::default_shown_types, .layer = l}};
  };
  return {layer(coops, view::CatalogLayer::coops_gauges),
          layer(ndbc, view::CatalogLayer::ndbc),
          layer(usgs, view::CatalogLayer::usgs),
          layer(coops, view::CatalogLayer::coops_predictions)};
}

/// The snapshots' stations as search entries, folded to ASCII lower case
/// (app folds with Qt; the names are ASCII in all but a few), repeated
/// until there are `count`.
std::vector<view::SearchEntry> search_entries(std::size_t count) {
  const auto lower = [](std::string_view text) {
    std::string out{text};
    std::ranges::transform(out, out.begin(), core::ascii::to_lower);
    return out;
  };
  std::vector<view::SearchEntry> one_round;
  for (const char* provider : {"noaa_coops", "usgs", "ndbc"}) {
    std::visit(
        [&](const auto& catalog) {
          for (const auto& e : catalog.entries()) {
            one_round.push_back(
                view::SearchEntry{.ref = view::CatalogRef{e.station.id},
                                  .id = lower(e.station.id.value()),
                                  .id_alias = {},
                                  .name = lower(e.station.name.view()),
                                  .location = e.station.location});
          }
        },
        snapshot(provider));
  }
  std::vector<view::SearchEntry> entries;
  entries.reserve(count);
  while (entries.size() < count) {
    const std::size_t take = std::min(count - entries.size(), one_round.size());
    entries.insert(
        entries.end(), one_round.begin(),
        std::next(one_round.begin(), static_cast<std::ptrdiff_t>(take)));
  }
  return entries;
}

}  // namespace

TEST_CASE("a station search at 40000 keys", "[.][benchmark][view]") {
  constexpr std::size_t keys = 40'000;
  const view::SearchIndex index{search_entries(keys)};
  const std::array<const view::SearchIndex*, 1> indexes{&index};
  const std::optional<core::Location> center =
      *core::Location::make({.lat = 30.4, .lon = -88.0});
  // The worst case first: one letter matches most names.
  for (const char* query : {"a", "e", "grand", "river", "8761724", "zzqx"}) {
    BENCHMARK(std::string{"search \""} + query + "\" over " +
              std::to_string(keys)) {
      return view::search(query, indexes, center);
    };
  }
}

TEST_CASE("payload builds per station snapshot", "[.][benchmark][view]") {
  for (const char* provider : {"noaa_coops", "usgs", "ndbc"}) {
    const io::StationCatalog catalog = snapshot(provider);
    BENCHMARK(std::string{"build_station_payload "} + provider) {
      return payload_of(catalog);
    };
  }
}

TEST_CASE("a pick over the three provider layers", "[.][benchmark][view]") {
  const auto coops = payload_of(snapshot("noaa_coops"));
  const auto usgs = payload_of(snapshot("usgs"));
  const auto ndbc = payload_of(snapshot("ndbc"));
  const auto layers = provider_layers(coops, usgs, ndbc);
  // Near Mobile Bay, where all three layers are dense.
  const auto pointer =
      core::to_mercator(*core::Location::make({.lat = 30.4, .lon = -88.0}));
  for (const double zoom : {5.0, 9.0, 13.0}) {
    const auto scale = mov::test::view::scale_at(zoom);
    BENCHMARK("pick at zoom " + std::to_string(static_cast<int>(zoom))) {
      return view::pick(layers, pointer, scale, view::pick_tolerance);
    };
  }
}

TEST_CASE("a pick zoomed out, where the reach holds thousands of stations",
          "[.][benchmark][view]") {
  const auto coops = payload_of(snapshot("noaa_coops"));
  const auto usgs = payload_of(snapshot("usgs"));
  const auto ndbc = payload_of(snapshot("ndbc"));
  const auto layers = provider_layers(coops, usgs, ndbc);
  struct Place {
    const char* name;
    core::Location location;
  };
  for (const Place& place :
       {Place{.name = "Washington DC",
              .location = *core::Location::make({.lat = 38.9, .lon = -77.04})},
        Place{
            .name = "Mobile Bay",
            .location = *core::Location::make({.lat = 30.4, .lon = -88.0})}}) {
    const auto pointer = core::to_mercator(place.location);
    for (const double zoom : {0.0, 1.0, 2.0, 3.0}) {
      const auto scale = mov::test::view::scale_at(zoom);
      // k: the stations within the tolerance of the pointer, all layers.
      std::size_t k = 0;
      for (const view::StationPayload* p : {&coops, &ndbc, &usgs}) {
        p->index().for_each_within(pointer,
                                   scale.distance_of(view::pick_tolerance),
                                   [&k](const core::Neighbor&) { ++k; });
      }
      BENCHMARK(std::string{"pick at zoom "} +
                std::to_string(static_cast<int>(zoom)) + " over " + place.name +
                ", k = " + std::to_string(k)) {
        return view::pick(layers, pointer, scale, view::pick_tolerance);
      };
    }
  }
}

namespace {

/// A year of one-minute values (525,600 samples). `jittered`: each step is
/// one minute plus 0 to 693 ms, and 3 % of the steps are ten-minute
/// outages (review c4-nate's adversary).
core::TimeSeries one_minute_year(bool jittered) {
  using namespace std::chrono_literals;
  constexpr std::size_t n = 525'600;
  // A fixed seed: every run measures the same series.
  std::seed_seq seed{2026U, 12U, 22U};
  std::mt19937_64 rng{seed};
  std::uniform_int_distribution<std::int64_t> jitter{0, 693};
  std::uniform_int_distribution<int> percent{0, 99};
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  times.reserve(n);
  samples.reserve(n);
  core::Time t{std::chrono::sys_days{std::chrono::year{2026} / 1 / 1}};
  for (std::size_t i = 0; i < n; ++i) {
    times.push_back(t);
    samples.push_back(core::finite_or_missing(static_cast<double>(i % 97)));
    const bool outage = jittered and percent(rng) < 3;
    t += outage ? 10min : 1min;
    if (jittered) {
      t += std::chrono::milliseconds{jitter(rng)};
    }
  }
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     core::SeriesMeta{});
  REQUIRE(made.has_value());
  return *std::move(made);
}

}  // namespace

TEST_CASE("PlotSeries::make over a one-minute year", "[.][benchmark][view]") {
  for (const bool jittered : {false, true}) {
    const core::TimeSeries year = one_minute_year(jittered);
    BENCHMARK(std::string{"PlotSeries::make, 525,600 samples, "} +
              (jittered ? "jittered with outages" : "regular")) {
      return view::PlotSeries::make(year);
    };
  }
}

namespace {

/// `year` as a water level in meters above MLLW: `quantity` is the
/// observations or their prediction.
core::TimeSeries water_level(const core::TimeSeries& year,
                             core::Quantity quantity) {
  auto level = year.with_samples(
      {year.samples().begin(), year.samples().end()},
      core::SeriesMeta::make(
          {.quantity = quantity, .unit = core::LengthUnit::meter}));
  REQUIRE(level.has_value());
  auto at_mllw = std::move(*level).assume_datum(core::VerticalDatum::mllw);
  REQUIRE(at_mllw.has_value());
  return *std::move(at_mllw);
}

/// `drawn`'s times, runs and step with the values of `converted`, the same
/// samples in another unit: the work a PlotSeries reused across a unit
/// change would still do.
struct Repacked {
  std::vector<core::Time> times;
  view::MinMaxIndex index;
  view::Runs runs;
  std::optional<core::Time::duration> step;
};
Repacked repacked(const view::PlotSeries& drawn,
                  const core::TimeSeries& converted) {
  std::vector<double> values;
  values.reserve(drawn.size());
  for (const core::Sample& sample : converted.samples()) {
    if (const std::optional<double> value = sample.value()) {
      values.push_back(*value);
    }
  }
  return {.times = {drawn.times().begin(), drawn.times().end()},
          .index = view::MinMaxIndex::make(std::move(values)),
          .runs = drawn.runs(),
          .step = drawn.step()};
}

}  // namespace

// Whether a unit change should reuse the runs and the step (docs/
// chart-design.md section 5.1): what the whole derivation takes for a
// gauge's pair, and what the reuse would save of it for each series.
TEST_CASE("display_series over a one-minute year", "[.][benchmark][view]") {
  for (const bool jittered : {false, true}) {
    const std::string kind = jittered ? "jittered with outages" : "regular";
    const core::TimeSeries year = one_minute_year(jittered);
    const core::TimeSeries observed =
        water_level(year, core::Quantity::water_level);
    const core::TimeSeries predicted =
        water_level(year, core::Quantity::water_level_prediction);
    REQUIRE(core::residual({.observed = observed, .predicted = predicted}));
    BENCHMARK("display_series, a pair and its residual, English, " + kind) {
      return view::display_series(
          {{.series = observed, .role = view::SeriesRole::observed},
           {.series = predicted, .role = view::SeriesRole::predicted}},
          core::UnitSystem::english);
    };
    const view::PlotSeries drawn = view::PlotSeries::make(observed);
    const auto converted = core::convert(observed, core::UnitSystem::english);
    REQUIRE(converted.has_value());
    BENCHMARK("one series, PlotSeries::make, " + kind) {
      return view::PlotSeries::make(*converted);
    };
    BENCHMARK("one series, runs and step reused, " + kind) {
      return repacked(drawn, *converted);
    };
  }
}
