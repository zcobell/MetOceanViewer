// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The view's tables and rules, checked at compile time (STATIC_REQUIRE; the
// _relaxed_constexpr twin runs them): each station type's default
// visibility, the marker radius table, the time-range presets, the CO-OPS
// product menu against core::offered, the palette slots, resolve_dark,
// frosting_enabled and watchdog_trips (docs/gui-design.md section 8).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/coops_product_menu.hpp"
#include "mov/view/frosting.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace view = mov::view;
using ST = core::StationType;
using view::MarkerKind;

constexpr view::Pixels px(double v) { return *view::Pixels::make(v); }
constexpr view::StyleZoom z(double v) { return *view::StyleZoom::make(v); }

}  // namespace

// ---- type visibility -------------------------------------------------------

TEST_CASE("every station type is shown at first but the predictions",
          "[view][types]") {
  STATIC_REQUIRE(view::shown_by_default(ST::coops_water_level));
  STATIC_REQUIRE(view::shown_by_default(ST::coops_met));
  STATIC_REQUIRE(view::shown_by_default(ST::coops_air_gap));
  STATIC_REQUIRE(not view::shown_by_default(ST::coops_predictions));
  STATIC_REQUIRE(view::shown_by_default(ST::usgs_stream));
  STATIC_REQUIRE(view::shown_by_default(ST::ndbc_buoy));
  STATIC_REQUIRE(view::shown_by_default(ST::ndbc_fixed));
  STATIC_REQUIRE(view::default_shown_types ==
                 core::TypeSet{ST::coops_water_level, ST::coops_met,
                               ST::coops_air_gap, ST::usgs_stream,
                               ST::ndbc_buoy, ST::ndbc_fixed});
}

// ---- pixels, zoom, scale ---------------------------------------------------

TEST_CASE("Pixels are finite and not negative", "[view][marker]") {
  constexpr double inf = std::numeric_limits<double>::infinity();
  STATIC_REQUIRE(view::Pixels::make(0.0)->value() == 0.0);
  STATIC_REQUIRE(view::Pixels::make(8.0)->value() == 8.0);
  STATIC_REQUIRE(view::Pixels::make(-1.0).error() ==
                 view::PixelsError::negative);
  STATIC_REQUIRE(view::Pixels::make(inf).error() ==
                 view::PixelsError::not_finite);
  STATIC_REQUIRE(
      view::Pixels::make(std::numeric_limits<double>::quiet_NaN()).error() ==
      view::PixelsError::not_finite);
  STATIC_REQUIRE(px(-0.0) == px(0.0));
  STATIC_REQUIRE(px(1) < px(2));
  STATIC_REQUIRE(px(2) > px(1));
  STATIC_REQUIRE((px(2) <=> px(2)) == 0);
}

TEST_CASE("a StyleZoom is any finite zoom", "[view][marker]") {
  STATIC_REQUIRE(view::StyleZoom::make(-3.5)->value() == -3.5);
  STATIC_REQUIRE(view::StyleZoom::make(22.0)->value() == 22.0);
  STATIC_REQUIRE(
      view::StyleZoom::make(-std::numeric_limits<double>::infinity()).error() ==
      view::StyleZoomError::not_finite);
  STATIC_REQUIRE(z(-0.0) == z(0.0));
  STATIC_REQUIRE(z(1) < z(2));
  STATIC_REQUIRE(z(2) > z(1));
  STATIC_REQUIRE((z(2) <=> z(2)) == 0);
}

TEST_CASE("a ViewScale turns pixels into Mercator distances",
          "[view][marker]") {
  STATIC_REQUIRE(view::ViewScale::make(0.0).error() ==
                 view::ViewScaleError::not_positive);
  STATIC_REQUIRE(view::ViewScale::make(-1e-6).error() ==
                 view::ViewScaleError::not_positive);
  STATIC_REQUIRE(
      view::ViewScale::make(std::numeric_limits<double>::infinity()).error() ==
      view::ViewScaleError::not_finite);
  // A view 1600 px wide showing a quarter of the world.
  constexpr core::MercatorView quarter{
      .center_x = 0.5, .center_y = 0.5, .width = 0.25, .height = 0.15};
  constexpr auto scale = view::ViewScale::of_view(quarter, px(1600));
  STATIC_REQUIRE(scale->world_widths_per_pixel() == 0.25 / 1600);
  STATIC_REQUIRE(scale->distance_of(px(8)).world_widths() == 8 * 0.25 / 1600);
  STATIC_REQUIRE(view::ViewScale::of_view(quarter, px(0)).error() ==
                 view::ViewScaleError::not_positive);
  constexpr core::MercatorView line{
      .center_x = 0.5, .center_y = 0.5, .width = 0.0, .height = 0.0};
  STATIC_REQUIRE(view::ViewScale::of_view(line, px(100)).error() ==
                 view::ViewScaleError::not_positive);
  // An overflowing product is the largest distance, never infinity.
  constexpr double big = std::numeric_limits<double>::max();
  STATIC_REQUIRE(
      view::ViewScale::make(big)->distance_of(px(big)).world_widths() == big);
  STATIC_REQUIRE(*view::ViewScale::make(1.0) == *view::ViewScale::make(1.0));
}

// ---- radius table ----------------------------------------------------------

TEST_CASE("every radius table is monotone", "[view][marker]") {
  for (const MarkerKind kind : view::every_marker_kind) {
    const auto stops = view::radius_stops(kind);
    CHECK(view::is_radius_table(stops));
  }
  STATIC_REQUIRE(std::ranges::all_of(view::every_marker_kind, [](MarkerKind k) {
    return view::is_radius_table(view::radius_stops(k));
  }));
  // Interpolated, the radius never shrinks as the zoom grows.
  STATIC_REQUIRE(std::ranges::all_of(view::every_marker_kind, [](MarkerKind k) {
    const auto at = [k](int tenths) {
      return view::marker_radius(k, z(tenths / 10.0));
    };
    return std::ranges::all_of(std::views::iota(-20, 240),
                               [&](int t) { return at(t) <= at(t + 1); });
  }));
}

TEST_CASE("is_radius_table refuses a table that is not", "[view][marker]") {
  using view::RadiusStop;
  constexpr auto stop = [](double zoom, double radius) {
    return RadiusStop{.zoom = z(zoom), .radius = px(radius)};
  };
  STATIC_REQUIRE(not view::is_radius_table({}));
  constexpr std::array one{stop(4, 3)};
  STATIC_REQUIRE(view::is_radius_table(one));
  constexpr std::array same_zoom{stop(4, 3), stop(4, 4)};
  STATIC_REQUIRE(not view::is_radius_table(same_zoom));
  constexpr std::array zoom_back{stop(4, 3), stop(2, 4)};
  STATIC_REQUIRE(not view::is_radius_table(zoom_back));
  constexpr std::array shrinking{stop(2, 4), stop(4, 3)};
  STATIC_REQUIRE(not view::is_radius_table(shrinking));
  constexpr std::array flat{stop(2, 4), stop(4, 4)};
  STATIC_REQUIRE(view::is_radius_table(flat));
}

TEST_CASE("marker_radius interpolates the table linearly", "[view][marker]") {
  // The station table: 2.5 px at zoom 0, 3.5 at 4, 5 at 8, 7 at 12, 9 at 16.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(0)) == px(2.5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(8)) == px(5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(10)) == px(6));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(16)) == px(9));
  // Held outside the stops.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(-2)) == px(2.5));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::station, z(22)) == px(9));
  // Each kind has its own table.
  STATIC_REQUIRE(view::marker_radius(MarkerKind::prediction, z(8)) == px(4));
  STATIC_REQUIRE(view::marker_radius(MarkerKind::project, z(8)) == px(5.5));
  STATIC_REQUIRE(view::radius_stops(MarkerKind::project).back().radius ==
                 px(9.5));
  // A prediction ring is drawn smaller than a station at every zoom.
  STATIC_REQUIRE(std::ranges::all_of(std::views::iota(0, 17), [](int zoom) {
    return view::marker_radius(MarkerKind::prediction, z(zoom)) <
           view::marker_radius(MarkerKind::station, z(zoom));
  }));
}

// ---- time-range presets ----------------------------------------------------

TEST_CASE("the presets are the latest 24 hours, 3 days and 5 days",
          "[view][presets]") {
  using std::chrono::hours;
  constexpr auto span_of = [](view::RangePreset p) {
    return view::info(p).span.duration();
  };
  STATIC_REQUIRE(span_of(view::RangePreset::last_24_hours) == hours{24});
  STATIC_REQUIRE(span_of(view::RangePreset::last_3_days) == hours{72});
  STATIC_REQUIRE(span_of(view::RangePreset::last_5_days) == hours{120});
  STATIC_REQUIRE(view::info(view::RangePreset::last_3_days).label == "3 d");
  STATIC_REQUIRE(view::range_of(view::RangePreset::last_24_hours) ==
                 core::QueryRange{
                     core::Latest{.span = core::WindowSpan::of<24, hours>()}});
}

TEST_CASE("a query range is a preset only when it is one", "[view][presets]") {
  STATIC_REQUIRE(std::ranges::all_of(view::every_range_preset, [](auto p) {
    return view::preset_of(view::range_of(p)) == p;
  }));
  constexpr core::QueryRange six_hours{
      core::Latest{.span = core::WindowSpan::of<6, std::chrono::hours>()}};
  STATIC_REQUIRE(not view::preset_of(six_hours));
  constexpr core::Time t0{};
  constexpr core::QueryRange custom{core::Between{
      .range = *core::TimeRange::make(t0, t0 + std::chrono::hours{24})}};
  STATIC_REQUIRE(not view::preset_of(custom));
}

// ---- CO-OPS product menu ---------------------------------------------------

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

constexpr Caps gauge() {
  Caps c{};
  c.observed = cc::ObservedSet{cc::Observed::six_minute, cc::Observed::hourly,
                               cc::Observed::one_minute};
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps met_only() {
  Caps c{};
  c.met = cc::MetSet{cc::Met::wind, cc::Met::air_pressure};
  return c;
}
constexpr Caps air_gap() {
  Caps c{};
  c.air_gap = true;
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps harmonic() {
  Caps c{};
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps subordinate() {
  Caps c{};
  c.predictions = cc::Predictions::hilo_only;
  return c;
}

/// The labels of the rows the station offers.
constexpr std::vector<std::string_view> labels(const Caps& caps) {
  std::vector<std::string_view> out;
  for (const view::CoopsMenuRow& row : view::offered_rows(caps)) {
    out.push_back(row.label);
  }
  return out;
}

constexpr bool labels_are(const Caps& caps,
                          std::initializer_list<std::string_view> expected) {
  return std::ranges::equal(labels(caps), expected);
}

/// The rows offered are exactly those core::offered accepts at every datum
/// the station serves, and the station's default product is one of them.
constexpr bool menu_agrees_with_offered(const Caps& caps) {
  const auto rows = view::offered_rows(caps);
  const bool exact = std::ranges::all_of(
      view::coops_product_menu, [&](const view::CoopsMenuRow& row) {
        const bool listed = std::ranges::contains(rows, row);
        return std::ranges::all_of(cc::every_datum, [&](cc::Datum d) {
          return not core::serves(caps, d) or
                 core::offered(caps, cc::product_of(row.choice, d))
                         .has_value() == listed;
        });
      });
  const auto choice = cc::default_product(caps);
  const bool has_default =
      not choice or
      std::ranges::contains(rows, *choice, &view::CoopsMenuRow::choice);
  return exact and has_default and
         rows.empty() == core::station_types(caps).empty();
}

}  // namespace

TEST_CASE("the CO-OPS menu offers what the station offers", "[view][menu]") {
  STATIC_REQUIRE(labels_are(
      gauge(), {"Observed vs predicted, 6 min", "Observed vs predicted, hourly",
                "Observed water level, 6 min", "Observed water level, hourly",
                "Observed water level, 1 min", "Predicted water level, 6 min",
                "Predicted water level, hourly"}));
  STATIC_REQUIRE(labels_are(met_only(), {"Wind", "Air pressure"}));
  STATIC_REQUIRE(
      labels_are(air_gap(), {"Predicted water level, 6 min",
                             "Predicted water level, hourly", "Air gap"}));
  STATIC_REQUIRE(labels_are(harmonic(), {"Predicted water level, 6 min",
                                         "Predicted water level, hourly"}));
  STATIC_REQUIRE(labels_are(subordinate(), {}));
  STATIC_REQUIRE(labels_are(Caps{}, {}));
}

TEST_CASE("the CO-OPS menu agrees with core::offered", "[view][menu]") {
  STATIC_REQUIRE(menu_agrees_with_offered(gauge()));
  STATIC_REQUIRE(menu_agrees_with_offered(met_only()));
  STATIC_REQUIRE(menu_agrees_with_offered(air_gap()));
  STATIC_REQUIRE(menu_agrees_with_offered(harmonic()));
  STATIC_REQUIRE(menu_agrees_with_offered(subordinate()));
  STATIC_REQUIRE(menu_agrees_with_offered(Caps{}));
  // A gauge with one series, its datums listed, and every met sensor.
  STATIC_REQUIRE(menu_agrees_with_offered([] {
    Caps c = met_only();
    c.observed = cc::ObservedSet{cc::Observed::hourly};
    c.datums_offered = cc::DatumSet{cc::Datum::mllw, cc::Datum::navd88};
    for (const cc::Met m : cc::every_met) {
      c.met.insert(m);
    }
    return c;
  }()));
}

// ---- palette ---------------------------------------------------------------

TEST_CASE("palette slots are 0 to 7", "[view][palette]") {
  constexpr auto index_of = [](view::PaletteSlot s) { return s.index(); };
  STATIC_REQUIRE(view::PaletteSlot::make(0).transform(index_of) == std::size_t{0});
  STATIC_REQUIRE(view::PaletteSlot::make(7).transform(index_of) == std::size_t{7});
  STATIC_REQUIRE(not view::PaletteSlot::make(8));
  STATIC_REQUIRE(view::PaletteSlot::make(2) < view::PaletteSlot::make(3));
}

namespace {

constexpr view::PaletteSlot slot(std::size_t i) {
  const auto made = view::PaletteSlot::make(i);
  if (not made) {
    throw std::out_of_range{"no such palette slot"};
  }
  return *made;
}

/// The slots of n layers added one after another.
constexpr std::vector<std::size_t> added(std::size_t n) {
  std::vector<view::PaletteSlot> layers;
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < n; ++i) {
    layers.push_back(view::next_palette_slot(layers));
    out.push_back(layers.back().index());
  }
  return out;
}

}  // namespace

TEST_CASE("layers take the palette slots in order", "[view][palette]") {
  STATIC_REQUIRE(view::next_palette_slot({}) == slot(0));
  STATIC_REQUIRE(std::ranges::equal(
      added(19), std::array<std::size_t, 19>{0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3,
                                             4, 5, 6, 7, 0, 1, 2}));
}

TEST_CASE("a freed palette slot is taken next", "[view][palette]") {
  // Layers 0, 1 and 3 remain after 2 was removed.
  constexpr std::array kept{slot(0), slot(1), slot(3)};
  STATIC_REQUIRE(view::next_palette_slot(kept) == slot(2));
  // Every slot once and 5 twice: the lowest of the once-used.
  constexpr std::array full{slot(0), slot(1), slot(2), slot(3), slot(4),
                            slot(5), slot(5), slot(6), slot(7)};
  STATIC_REQUIRE(view::next_palette_slot(full) == slot(0));
  constexpr std::array crowded{slot(0), slot(0), slot(1), slot(2), slot(3),
                               slot(4), slot(5), slot(6), slot(7)};
  STATIC_REQUIRE(view::next_palette_slot(crowded) == slot(1));
}

// ---- color scheme ----------------------------------------------------------

TEST_CASE("resolve_dark truth table", "[view][appearance]") {
  using P = view::ThemePreference;
  using S = view::SystemScheme;
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::unknown));
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::light));
  STATIC_REQUIRE(not view::resolve_dark(P::light, S::dark));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::unknown));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::light));
  STATIC_REQUIRE(view::resolve_dark(P::dark, S::dark));
  STATIC_REQUIRE(not view::resolve_dark(P::system, S::unknown));
  STATIC_REQUIRE(not view::resolve_dark(P::system, S::light));
  STATIC_REQUIRE(view::resolve_dark(P::system, S::dark));
}

// ---- frosting --------------------------------------------------------------

namespace {

using view::ContrastPreference;
using view::DeviceType;
using view::RendererFacts;
using view::TranslucentPanels;
using view::Watchdog;

constexpr RendererFacts device(DeviceType type, std::string_view name) {
  return view::RhiDevice{.type = type, .name = std::string{name}};
}

}  // namespace

TEST_CASE("renders_on_gpu", "[view][frosting]") {
  STATIC_REQUIRE(view::renders_on_gpu(
      device(DeviceType::discrete, "NVIDIA GeForce RTX 4070")));
  STATIC_REQUIRE(
      view::renders_on_gpu(device(DeviceType::integrated, "Apple M2")));
  STATIC_REQUIRE(view::renders_on_gpu(
      device(DeviceType::unknown, "Mesa Intel(R) UHD Graphics 620")));
  STATIC_REQUIRE(not view::renders_on_gpu(view::SoftwareAdaptation{}));
  STATIC_REQUIRE(not view::renders_on_gpu(device(DeviceType::cpu, "")));
  // llvmpipe on OpenGL reports an unknown device: named, case ignored.
  STATIC_REQUIRE(not view::renders_on_gpu(
      device(DeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)")));
  STATIC_REQUIRE(not view::renders_on_gpu(
      device(DeviceType::unknown, "LLVMPIPE (LLVM 19.1.7, 256 bits)")));
  STATIC_REQUIRE(not view::renders_on_gpu(
      device(DeviceType::integrated, "Google SwiftShader")));
  STATIC_REQUIRE(not view::renders_on_gpu(
      device(DeviceType::unknown, "Microsoft Basic Render Driver")));
  STATIC_REQUIRE(not view::renders_on_gpu(
      device(DeviceType::unknown, "microsoft basic render driver")));
}

namespace {

/// The rule of docs/gui-design.md section 6.5, written out as its four
/// conditions, to check the function against every combination.
constexpr bool rule(TranslucentPanels setting, bool gpu,
                    ContrastPreference contrast, Watchdog watchdog) {
  const bool on_or_auto = setting != TranslucentPanels::off;
  const bool skips = setting == TranslucentPanels::on;
  return on_or_auto and (skips or gpu) and
         contrast != ContrastPreference::high_contrast and
         (skips or watchdog == Watchdog::clear);
}

/// The renderers of the truth table. Made one at a time, not kept in an
/// array: GCC 14 cannot copy a short std::string held in an array element
/// in a constant expression.
constexpr RendererFacts renderer_case(int i) {
  switch (i) {
    case 0:
      return view::SoftwareAdaptation{};
    case 1:
      return device(DeviceType::cpu, "CPU");
    case 2:
      return device(DeviceType::unknown, "llvmpipe (LLVM 15.0.7, 256 bits)");
    default:
      break;
  }
  return device(DeviceType::discrete, "AMD Radeon RX 7600");
}

constexpr bool frosting_truth_table() {
  for (const auto setting : {TranslucentPanels::automatic,
                             TranslucentPanels::on, TranslucentPanels::off}) {
    for (int r = 0; r < 4; ++r) {
      const RendererFacts renderer = renderer_case(r);
      for (const auto contrast : {ContrastPreference::no_preference,
                                  ContrastPreference::high_contrast}) {
        for (const auto watchdog : {Watchdog::clear, Watchdog::tripped}) {
          if (view::frosting_enabled(setting, renderer, contrast, watchdog) !=
              rule(setting, view::renders_on_gpu(renderer), contrast,
                   watchdog)) {
            return false;
          }
        }
      }
    }
  }
  return true;
}

}  // namespace

TEST_CASE("frosting_enabled truth table", "[view][frosting]") {
  constexpr auto gpu = [] { return device(DeviceType::discrete, "GPU"); };
  constexpr auto no_pref = ContrastPreference::no_preference;
  constexpr auto high = ContrastPreference::high_contrast;
  STATIC_REQUIRE(view::frosting_enabled(TranslucentPanels::automatic, gpu(),
                                        no_pref, Watchdog::clear));
  STATIC_REQUIRE(not view::frosting_enabled(TranslucentPanels::automatic, gpu(),
                                            no_pref, Watchdog::tripped));
  STATIC_REQUIRE(not view::frosting_enabled(TranslucentPanels::automatic,
                                            view::SoftwareAdaptation{}, no_pref,
                                            Watchdog::clear));
  STATIC_REQUIRE(not view::frosting_enabled(TranslucentPanels::automatic, gpu(),
                                            high, Watchdog::clear));
  // On skips the renderer and the watchdog, never the contrast.
  STATIC_REQUIRE(view::frosting_enabled(TranslucentPanels::on,
                                        view::SoftwareAdaptation{}, no_pref,
                                        Watchdog::tripped));
  STATIC_REQUIRE(not view::frosting_enabled(TranslucentPanels::on, gpu(), high,
                                            Watchdog::clear));
  STATIC_REQUIRE(not view::frosting_enabled(TranslucentPanels::off, gpu(),
                                            no_pref, Watchdog::clear));
  STATIC_REQUIRE(frosting_truth_table());
}

// ---- watchdog --------------------------------------------------------------

namespace {

using std::chrono::milliseconds;
using std::chrono::nanoseconds;
using view::FrameSample;

/// `count` frames `interval` apart from `start`, each costing `cost`.
constexpr void frames(std::vector<FrameSample>& out, int count,
                      milliseconds interval, milliseconds cost,
                      milliseconds start) {
  for (int i = 0; i < count; ++i) {
    out.push_back({.began = start + (i * interval), .cost = cost});
  }
}

constexpr bool trips(int count, milliseconds interval, milliseconds cost) {
  std::vector<FrameSample> s;
  frames(s, count, interval, cost, milliseconds{0});
  return view::watchdog_trips(s);
}

}  // namespace

TEST_CASE("the watchdog trips on a slow renderer", "[view][frosting]") {
  // 30 fps at 30 ms a frame for 2.5 s.
  STATIC_REQUIRE(trips(76, milliseconds{33}, milliseconds{30}));
  // Not before 2 s of movement.
  STATIC_REQUIRE(not trips(60, milliseconds{33}, milliseconds{30}));
  STATIC_REQUIRE(not view::watchdog_trips({}));
  STATIC_REQUIRE(not trips(1, milliseconds{33}, milliseconds{300}));
  // Exactly the budget is within it.
  STATIC_REQUIRE(not trips(120, milliseconds{20}, milliseconds{25}));
  STATIC_REQUIRE(trips(120, milliseconds{20}, milliseconds{26}));
}

TEST_CASE("a slow drag on a fast GPU does not trip the watchdog",
          "[view][frosting]") {
  // Frames far apart (the map moves rarely), each cheap: 3 s at 12 fps.
  STATIC_REQUIRE(not trips(37, milliseconds{83}, milliseconds{4}));
}

TEST_CASE("GUI stalls that bunch frames do not trip the watchdog",
          "[view][frosting]") {
  // Bursts of three frames 2 ms apart, every 90 ms, each cheap.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    for (int burst = 0; burst < 40; ++burst) {
      frames(s, 3, milliseconds{2}, milliseconds{3}, milliseconds{burst * 90});
    }
    return view::watchdog_trips(s);
  }());
}

TEST_CASE("the watchdog judges the latest 2 s of movement",
          "[view][frosting]") {
  // Idle gaps add no movement: 1 s, a 5 s pause, then 0.9 s, all costly.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 46, milliseconds{20}, milliseconds{40}, milliseconds{6000});
    return view::watchdog_trips(s);
  }());
  // 1.2 s after the pause reaches the window.
  STATIC_REQUIRE([] {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 61, milliseconds{20}, milliseconds{40}, milliseconds{6000});
    return view::watchdog_trips(s);
  }());
  // Costly frames older than the latest 2 s do not count.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 150, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 120, milliseconds{20}, milliseconds{5}, milliseconds{3000});
    return view::watchdog_trips(s);
  }());
  // A clock that went back adds no movement: 0.98 s twice.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 50, milliseconds{20}, milliseconds{40}, milliseconds{5000});
    frames(s, 50, milliseconds{20}, milliseconds{40}, milliseconds{0});
    return view::watchdog_trips(s);
  }());
}

TEST_CASE("the watchdog trips when more than half the window is costly",
          "[view][frosting]") {
  constexpr auto alternating = [](int costly_every) {
    std::vector<FrameSample> s;
    s.reserve(101);
    for (int i = 0; i < 101; ++i) {
      s.push_back(
          {.began = milliseconds{20} * i,
           .cost = i % costly_every == 0 ? milliseconds{40} : milliseconds{5}});
    }
    return view::watchdog_trips(s);
  };
  // 101 frames, 2 s: 51 costly of 101 trips, 34 of 101 does not.
  STATIC_REQUIRE(alternating(2));
  STATIC_REQUIRE(not alternating(3));
  // A window of an even count (102 frames, 2 s of movement around an idle
  // gap): half costly is not more than half, one more is.
  constexpr auto around_gap = [](int costly) {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{5}, milliseconds{0});
    frames(s, 51, milliseconds{20}, milliseconds{5}, milliseconds{1500});
    for (int i = 0; i < costly; ++i) {
      s[static_cast<std::size_t>(i)].cost = milliseconds{40};
    }
    return view::watchdog_trips(s);
  };
  STATIC_REQUIRE(not around_gap(51));
  STATIC_REQUIRE(around_gap(52));
}
