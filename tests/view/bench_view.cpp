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
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/nested_rings.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/peak_against.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/search.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_payload.hpp"
#include "pairing_support.hpp"
#include "snapshot_gauges.hpp"
#include "snapshot_layers.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;

using mov::test::view::payload_of;
using mov::test::view::snapshot;
using mov::test::view::SnapshotPayloads;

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
    const mov::test::view::ShownCatalog catalog = snapshot(provider);
    BENCHMARK(std::string{"build_station_payload "} + provider) {
      return payload_of(catalog);
    };
  }
}

TEST_CASE("a pick over the three provider layers", "[.][benchmark][view]") {
  const SnapshotPayloads payloads;
  const auto layers = payloads.layers();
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
  const SnapshotPayloads payloads;
  const auto layers = payloads.layers();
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
      for (const view::StationPayload* p :
           {&payloads.coops, &payloads.ndbc, &payloads.usgs}) {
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

// Run with every settled hover and selection (MapMarks), over all 19,617
// stations.
TEST_CASE("the stations here, over the three provider layers",
          "[.][benchmark][view]") {
  const SnapshotPayloads payloads;
  const auto layers = payloads.layers(mov::test::view::all_types());
  struct Place {
    const char* name;
    std::string_view gauge;
    double zoom;
  };
  for (const Place& place :
       {Place{.name = "Pilottown", .gauge = "8760721", .zoom = 9.0},
        Place{.name = "Tampa", .gauge = "8726674", .zoom = 4.1},
        Place{
            .name = "Tampa, the whole world", .gauge = "8726674", .zoom = 0}}) {
    const view::StationRef station = SnapshotPayloads::ref_of(place.gauge);
    const core::MercatorPoint at = payloads.place_of(place.gauge);
    const auto scale = mov::test::view::scale_at(place.zoom);
    const std::size_t here =
        view::markers_here(layers, station, at, scale).size();
    BENCHMARK(std::string{"markers_here at "} + place.name + ", " +
              std::to_string(here) + " here") {
      return view::markers_here(layers, station, at, scale);
    };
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

// What the GUI thread does as a layer is shown or hidden: three runs over the
// same stations, every one of them nested.
TEST_CASE("nested rings of three layers of 20,000 stations",
          "[.][benchmark][view]") {
  constexpr std::size_t stations = 20'000;
  const auto locations = core::to_vector(
      std::views::iota(std::size_t{0}, stations) |
      std::views::transform([](std::size_t i) {
        const std::size_t column = i / 200;
        return core::Location::make(
                   {.lat = 20.0 + (static_cast<double>(i % 200) * 0.1),
                    .lon = -98.0 + (static_cast<double>(column) * 0.2)})
            .value();
      }));
  const auto layers = core::to_vector(
      std::views::iota(std::uint32_t{0}, std::uint32_t{3}) |
      std::views::transform([&locations](std::uint32_t id) {
        return view::build_project_payload(view::LayerId{id}, locations);
      }));
  const auto shown = core::to_vector(
      layers |
      std::views::transform([](const view::ProjectPayload& p) { return &p; }));
  BENCHMARK("nest_rings") { return view::nest_rings(shown); };
  const std::vector<view::LayerRings> rings = view::nest_rings(shown);
  std::vector<view::SourceLayer> drawn;
  drawn.reserve(shown.size());
  // A loop: layers and rings side by side.
  for (std::size_t i = 0; i < shown.size(); ++i) {
    drawn.push_back({.payload = shown[i], .rings = rings[i]});
  }
  BENCHMARK("project_source") { return view::project_source(drawn); };
}

// The payload is made on the pool, as the layer
// comes and after an edit of its classes; the source is joined on the GUI
// thread then; a pick is asked for at every move of the pointer.
TEST_CASE("20,000 high-water marks", "[.][benchmark][view]") {
  constexpr std::size_t count = 20'000;
  const auto metres = [](double v) {
    return core::Length::in(v, core::LengthUnit::meter);
  };
  const auto marks = core::to_vector(
      std::views::iota(std::size_t{0}, count) |
      std::views::transform([&metres](std::size_t i) {
        const double error = (static_cast<double>(i % 41) * 0.1) - 2.0;
        const double observed = 2.0 + (static_cast<double>(i % 1'009) * 0.005);
        const std::size_t column = i / 100;
        return core::HighWaterMark{
            .location =
                core::Location::make(
                    {.lat = 38.5 + (static_cast<double>(i % 100) * 0.01),
                     .lon = -76.25 + (static_cast<double>(column) * 0.0075)})
                    .value(),
            .ground = metres(0),
            .observed = metres(observed),
            .modeled = i % 9 == 0
                           ? core::WetDry{core::Dry{}}
                           : core::WetDry{core::Wet{metres(observed + error)}}};
      }));
  const core::ErrorClasses classes =
      core::ErrorClasses::defaults(core::MarkUnit::meter);
  const auto index = core::PointIndex::build(core::to_vector(
      marks | std::views::transform(&core::HighWaterMark::location)));
  BENCHMARK("hwm_payload") {
    return view::hwm_payload(view::LayerId{1}, marks, classes);
  };
  const view::HwmPayload payload =
      view::hwm_payload(view::LayerId{1}, marks, classes);
  BENCHMARK("hwm_totals") { return view::hwm_totals(marks); };
  const view::HwmTotals totals = view::hwm_totals(marks);
  BENCHMARK("hwm_plot") {
    return view::hwm_plot(totals, {}, core::LengthUnit::meter);
  };
  const auto axes = view::hwm_plot(totals, {}, core::LengthUnit::meter).axes;
  REQUIRE(axes);
  BENCHMARK("hwm_discs, 600 px") {
    return view::hwm_discs(marks, payload.categories(), *axes, 600.0);
  };
  BENCHMARK("nearest_mark") {
    return view::nearest_mark(marks, *axes, {.across = 0.5, .up = 0.5}, 0.02);
  };
  BENCHMARK("stepped_mark") {
    return view::stepped_mark(marks, 100, view::PlotStep::right);
  };
  const std::array layers{&payload};
  BENCHMARK("hwm_source") { return view::hwm_source(layers); };
  const std::array picked{
      view::PickLayer{view::HwmPickLayer{.index = index, .payload = payload}}};
  const core::MercatorPoint pointer =
      core::to_mercator(marks[count / 2].location);
  for (const double zoom : {4.0, 10.0}) {
    const auto scale = mov::test::view::scale_at(zoom);
    BENCHMARK("pick at zoom " + std::to_string(static_cast<int>(zoom))) {
      return view::pick(picked, pointer, scale, view::pick_tolerance);
    };
  }
}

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
TEST_CASE("peak_against over a year of 6-minute values",
          "[.][benchmark][view]") {
  // Two gauges as Compare has them in a row against the highlighted one.
  const auto gauge = [](double top) {
    core::TimeAxis times;
    std::vector<core::Sample> samples;
    for (std::size_t i = 0; i < 87'600; ++i) {
      times.emplace_back(std::chrono::minutes{6 * i});
      samples.push_back(
          core::finite_or_missing(top * std::sin(static_cast<double>(i) / 20)));
    }
    return view::ShownSeries::make(
        mov::test::must(core::TimeSeries::make(
            std::move(times), std::move(samples),
            core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                                    .unit = core::LengthUnit::meter}))),
        view::SeriesRole::observed, 0);
  };
  const view::ShownSeries one = gauge(1.0);
  const view::ShownSeries other = gauge(2.0);
  BENCHMARK("peak_against") {
    return view::peak_against(one, other, std::nullopt);
  };
}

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
      return view::display_series({{.series = observed,
                                    .role = view::InputRole::observed,
                                    .surface = std::nullopt},
                                   {.series = predicted,
                                    .role = view::InputRole::predicted,
                                    .surface = std::nullopt}},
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

TEST_CASE("a run of 3000 stations beside every gauge", "[.][benchmark][view]") {
  namespace t = mov::test::pairing;
  // One in ten is 30 m from a gauge, the others are 4 km from one.
  constexpr std::size_t stations = 3'000;
  view::PairingInputs inputs{.gauges = mov::test::view::snapshot_gauges()};
  std::vector<core::Location> gauges;
  view::for_each_catalog_provider([&]<class P>() {
    const auto& network = t::installed_of<P>(inputs.gauges);
    WARN(network.catalog().size() << " gauges");
    std::ranges::transform(
        network.catalog().entries(), std::back_inserter(gauges),
        [](const auto& entry) { return entry.station.location; });
  });
  std::mt19937_64 random{7};  // NOLINT(cert-msc51-cpp): the same every time
  std::vector<core::Location> places;
  std::ranges::generate_n(
      std::back_inserter(places), static_cast<std::ptrdiff_t>(stations), [&] {
        const core::Location gauge = gauges[random() % gauges.size()];
        return t::north_of(gauge, random() % 10 == 0 ? 30.0 : -4000.0);
      });
  inputs.layers.push_back(t::run(1, places));
  inputs.layers.push_back(t::observations(2, places));
  view::PairingInputs without_file = inputs;
  without_file.layers.pop_back();

  const auto pair_all = [](const view::PairingInputs& of) {
    std::size_t paired = 0;
    for (std::uint32_t i = 0; i < stations; ++i) {
      const auto pairing =
          view::pairing_of(of, t::station(1, i), t::water_level);
      paired += pairing and std::holds_alternative<view::Paired>(*pairing);
    }
    return paired;
  };
  WARN(pair_all(without_file) << " of " << stations << " with a gauge");
  BENCHMARK("pairing_of, every station, gauges only") {
    return pair_all(without_file);
  };
  BENCHMARK("pairing_of, every station, a file of observations first") {
    return pair_all(inputs);
  };
  BENCHMARK("pairing_of, one station") {
    return view::pairing_of(without_file, t::station(1), t::water_level);
  };
  // A run far from every gauge, in the middle of the South Atlantic.
  view::PairingInputs far = without_file;
  far.layers = {t::run(
      1, core::to_vector(std::views::iota(0U, stations) |
                         std::views::transform([](std::size_t i) {
                           return t::north_of(t::at(-35.0, -15.0),
                                              static_cast<double>(i) * 500.0);
                         })))};
  REQUIRE(pair_all(far) == 0);
  BENCHMARK("pairing_of, every station, far from every gauge") {
    return pair_all(far);
  };
  const auto beyond = [](const view::PairingInputs& of) {
    return view::nearest_beyond(of, t::station(1), t::water_level);
  };
  REQUIRE(beyond(far));
  BENCHMARK("nearest_beyond, one station 4 km from a gauge") {
    return beyond(without_file);
  };
  BENCHMARK("nearest_beyond, one station far from every gauge") {
    return beyond(far);
  };
  BENCHMARK("runs_beside, one gauge of the file") {
    return view::shown_runs_beside(inputs, t::station(2), t::water_level);
  };
  const view::PairingInputs again = inputs;
  BENCHMARK("the inputs are the same") { return inputs == again; };
  view::for_each_catalog_provider([&]<class P>() {
    const io::Catalog<P>& catalog = t::installed_of<P>(inputs.gauges).catalog();
    const auto shared = std::make_shared<const io::Catalog<P>>(catalog);
    BENCHMARK("an index of " + std::to_string(catalog.size()) + " gauges") {
      return view::SharedGauges<P>{shared};
    };
  });
}
