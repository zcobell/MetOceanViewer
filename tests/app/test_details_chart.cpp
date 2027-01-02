// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What Details gives its chart (docs/chart-design.md §6.2): the content of
// the display installed, and what each kind of change keeps of the window
// and of the hidden series, its fetches included. The rule itself is
// test_content_policy.cpp's.

#include <QByteArray>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimeZone>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/details_chart.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::Chart;
using mov::app::ChartParameter;
using mov::app::ChartState;
using mov::app::ChartSubject;
using mov::app::Details;
using mov::app::Ready;
using mov::test::GlobalPool;
using mov::test::must;
using mov::test::app::buoy;
using mov::test::app::pensacola;
using mov::test::app::river;
using mov::test::app::test_now;
using mov::test::providers::answer;
using mov::test::providers::bytes_of;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::json;
using Rig = mov::test::app::DetailsRig;
using namespace std::chrono_literals;

const Ready& ready(const Rig& rig) {
  const auto* const state = std::get_if<Ready>(&rig.details.state());
  REQUIRE(state != nullptr);
  return *state;
}

/// Whether the display shown is in the units, zone and column chosen.
bool landed(const Rig& rig) {
  const auto* const state = std::get_if<Ready>(&rig.details.state());
  return state != nullptr and state->inputs == rig.inputs();
}

/// How often `signal` comes from now on.
template <class Sender, class Signal>
std::shared_ptr<const int> count(const Sender& sender, Signal signal) {
  auto times = std::make_shared<int>(0);
  QObject::connect(&sender, signal, &sender, [times] { ++*times; });
  return times;
}

/// `station` selected and its data shown.
void show(Rig& rig, const view::StationRef& station) {
  rig.select(station);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
}

/// The chart as a user leaves it: a quarter of the span shown, Observed
/// hidden and the residual, if there is one, shown.
ChartState leave_changed(Rig& rig) {
  Chart& chart = *rig.details.chart();
  chart.zoomAt(0.5, 0.25);
  chart.setVisible(0, false);
  chart.setVisible(2, true);
  const ChartState state = mov::test::must(chart.state());
  // Not REQUIRE_FALSE: in this helper clang's analyzer follows its flags into
  // Catch2 and calls them out of range.
  REQUIRE(not state.viewport.at_full_span());
  return state;
}

/// The debut of the lines shown: one for all of a station's.
int debut(Rig& rig) {
  const auto series = rig.details.chart()->content().series();
  // Not REQUIRE_FALSE: see leave_changed.
  REQUIRE(not series.empty());
  const std::optional<mov::app::Debut> first = series.front().debut;
  CHECK(std::ranges::all_of(series, [&first](const mov::app::ChartSeries& s) {
    return s.debut == first;
  }));
  return mov::test::must(first).serial;
}

/// Whether the chart is as on a new selection.
bool at_first_sight(const Rig& rig, Chart& chart) {
  return chart.viewport() and chart.viewport()->at_full_span() and
         std::ranges::equal(ready(rig).shown->series().series,
                            chart.visibility(), {}, &view::ShownSeries::visible,
                            std::identity{});
}

/// The subject of a fetch's answer to `request`, of which it reads no series.
ChartSubject subject_of(const view::StationRef& station,
                        const view::RequestState& request,
                        const view::DisplayedSeries& shown) {
  return mov::app::chart_subject(
      mov::app::FetchedArrival{
          .raw = std::shared_ptr<const mov::app::RawSeries>{},
          .station = station,
          .asked = request.range,
          .request = request,
          .requested = *core::range_at(request.range, test_now()),
          .fetched = test_now()},
      shown);
}

}  // namespace

TEST_CASE("chart_subject: the station, its parameter and the range",
          "[app][details][chart]") {
  const auto catalog = mov::test::app::coops_stations();
  const view::DisplayedSeries nothing;
  const view::RequestState gauge{
      .range = view::default_range,
      .station = view::start_choice(pensacola(), catalog.get())};
  const ChartSubject subject = subject_of(pensacola(), gauge, nothing);
  CHECK(subject.station == pensacola());
  CHECK(subject.range == view::default_range);
  CHECK(std::holds_alternative<core::coops::ProductChoice>(subject.parameter));

  SECTION("a datum is no part of it; a product is") {
    view::RequestState edited = gauge;
    REQUIRE(view::choose_datum(edited, 0) == view::EditEffect::request_edited);
    REQUIRE(edited != gauge);
    CHECK(subject_of(pensacola(), edited, nothing) == subject);
    REQUIRE(view::choose_product(edited, 1) ==
            view::EditEffect::request_edited);
    CHECK(subject_of(pensacola(), edited, nothing) != subject);
  }
  SECTION("a buoy's is the column shown, however it was chosen") {
    const view::DisplayedSeries wind = view::display_series(
        {{.series = *core::TimeSeries::make(
              {test_now()}, {core::finite_or_missing(1.0)},
              core::SeriesMeta::make({.quantity = core::Quantity::wind_speed})),
          .role = view::InputRole::other,
          .surface = std::nullopt}},
        core::UnitSystem::metric);
    const auto of = [&](std::optional<view::NdbcColumn> column,
                        const view::DisplayedSeries& shown) {
      view::StationChoice choice = view::start_choice(buoy(), nullptr);
      std::get<view::NdbcChoice>(choice).column = column;
      return subject_of(
          buoy(), {.range = view::default_range, .station = choice}, shown);
    };
    CHECK(of(std::nullopt, wind) == of(view::NdbcColumn::wind_speed, wind));
    CHECK(of(std::nullopt, wind).parameter ==
          ChartParameter{core::QuantityId{core::Quantity::wind_speed}});
    CHECK(of(std::nullopt, nothing).parameter == ChartParameter{});
  }
  SECTION("a site whose series are not known has none") {
    CHECK(subject_of(river(),
                     {.range = view::default_range,
                      .station = view::start_choice(river(), nullptr)},
                     nothing)
              .parameter == ChartParameter{});
  }
  SECTION("a project station has no range: its series are whole") {
    const view::ProjectStationRef ref{.layer = view::LayerId{1}, .station = 0};
    CHECK(mov::app::chart_subject(
              mov::app::ProjectArrival{
                  .raw = {.layer = nullptr,
                          .station = ref.station,
                          .settings = core::SeriesSettings::as_read({}),
                          .role = view::LayerRole::observations},
                  .station = ref},
              nothing) ==
          ChartSubject{.station = ref, .parameter = {}, .range = std::nullopt});
  }
}

// ---- Through Details ----

TEST_CASE("the chart, the rows, the tiles and the footer are one display",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.set_zone("America/Chicago");
  Chart& chart = *rig.details.chart();
  CHECK(chart.content().series().empty());
  CHECK_FALSE(chart.viewport().has_value());

  // At each signal of the chart the state is already the new one, and at
  // stateChanged everything is.
  bool agree = true;
  const auto unit_of_chart = [&chart] {
    const auto series = chart.content().series();
    return series.empty() ? std::optional<core::Unit>{}
                          : series.front().series->series().meta().unit();
  };
  const auto unit_of_state = [&rig] {
    const auto* const state = std::get_if<Ready>(&rig.details.state());
    return state == nullptr
               ? std::optional<core::Unit>{}
               : state->shown->series().series.front().series().meta().unit();
  };
  QObject::connect(&chart, &Chart::contentChanged, &chart, [&] {
    agree =
        agree and unit_of_chart() == unit_of_state() and
        rig.details.summary().isEmpty() == chart.content().series().empty() and
        rig.details.series()->rowCount({}) ==
            static_cast<int>(chart.content().series().size());
  });
  QObject::connect(&rig.details, &Details::stateChanged, &chart, [&] {
    agree = agree and unit_of_chart() == unit_of_state() and
            rig.stat_values().isEmpty() == chart.content().series().empty();
  });
  show(rig, pensacola());

  // The display's own series, shared.
  const auto& shown = ready(rig).shown->series().series;
  const auto series = chart.content().series();
  REQUIRE(series.size() == 3);
  for (std::size_t i = 0; i < series.size(); ++i) {
    CHECK(series[i].series.get() == &shown[i]);
    CHECK(series[i].owner == pensacola());
    CHECK(series[i].label ==
          rig.series_role(static_cast<int>(i),
                          mov::app::SeriesListModel::LabelRole));
  }
  CHECK(series[2].label == QStringLiteral("Residual"));
  CHECK(chart.content().panes(mov::app::PaneLayout::overlay).size() == 2);

  // Its span is the range asked for: the 3 days up to the request, though
  // the data are its first 12 minutes. In the zone chosen, a day around it.
  CHECK((chart.content().span() ==
         mov::test::providers::span(test_now() - 72h, test_now())));
  CHECK(chart.content().zone() ==
        mov::app::zone_offsets(QTimeZone{QByteArrayLiteral("America/Chicago")},
                               mov::test::must(chart.content().span())));
  CHECK(at_first_sight(rig, chart));

  // Other units: one new content, one new state.
  const auto contents = count(chart, &Chart::contentChanged);
  const auto states = count(rig.details, &Details::stateChanged);
  rig.display.chooseUnits(1);
  REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  CHECK(unit_of_chart() == core::Unit{core::LengthUnit::foot});
  CHECK(rig.stat_values().front() == QStringLiteral("1.0 ft"));
  CHECK(*contents == 1);
  CHECK(*states == 1);
  CHECK(agree);
}

TEST_CASE("a change that does not concern the window or the series keeps them",
          "[app][details][chart]") {
  bool refuse = false;
  Rig rig{[&refuse](const HttpRequest& r) {
    return refuse
               ? json(bytes_of("io/coops/error_datum_not_at_station.json"), 400)
               : answer(r);
  }};
  rig.set_zone("UTC");
  show(rig, pensacola());
  const Chart& chart = *rig.details.chart();
  const ChartState left = leave_changed(rig);

  SECTION("the units") {
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  }
  SECTION("the zone") {
    rig.set_zone("America/Chicago");
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
    CHECK(chart.content().zone().clock_at(test_now()).offset == -5h);
  }
  SECTION("the datum, which is a new fetch") {
    rig.query.chooseDatum(0);
    rig.time.advance(0ms);
    REQUIRE(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.settle());
  }
  SECTION("a refresh that fails, then one that does not") {
    refuse = true;
    const auto contents = count(chart, &Chart::contentChanged);
    rig.details.retry();
    REQUIRE(rig.settle());
    REQUIRE_FALSE(rig.details.notRefreshed().isEmpty());
    CHECK(*contents == 0);
    refuse = false;
    rig.details.retry();
    REQUIRE(rig.settle());
  }
  SECTION("a refresh asked while the data are shown") {
    rig.details.retry();
    REQUIRE(rig.settle());
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(chart.state() == left);
  CHECK(chart.content().series().size() == 3);
}

TEST_CASE("the keyboard's crosshair outlives all but another range or station",
          "[app][details][chart]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.set_zone("UTC");
  show(rig, pensacola());
  mov::app::ChartSurface& panel = *rig.details.chart()->panel();
  panel.setGeometry(
      {.width_px = 440.0,
       .device_pixel_ratio = 1.0,
       .pane_heights_px = {140.0, 96.0, 96.0},
       .time_labels = {.time_px = 60.0, .day_px = 60.0, .month_px = 60.0},
       .min_value_spacing_px = 24.0,
       .zoom_pill_px = 34.0,
       .now_label_px = 16.0});
  panel.setActive(true);
  rig.time.advance(0ms);
  panel.stepCursor(1);
  rig.time.advance(0ms);
  const mov::app::ChartCursor before = panel.cursor();
  REQUIRE(before.shown);
  REQUIRE(before.keyed);

  SECTION("other units: the same time, its values anew") {
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
    rig.time.advance(0ms);
    CHECK(panel.cursor().keyed);
    CHECK(panel.cursor().time_text == before.time_text);
    CHECK(panel.cursor().description != before.description);
  }
  SECTION("another zone: the same place, its time in it") {
    rig.set_zone("America/Chicago");
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
    rig.time.advance(0ms);
    CHECK(panel.cursor().keyed);
    CHECK(panel.cursor().x == before.x);
    CHECK(panel.cursor().time_text != before.time_text);
  }
  SECTION("a refresh, during which it stays") {
    rig.details.retry();
    rig.time.advance(0ms);
    CHECK(panel.cursor() == before);
    REQUIRE(rig.settle());
    rig.time.advance(0ms);
    CHECK(panel.cursor() == before);
  }
  SECTION("another datum") {
    rig.query.chooseDatum(0);
    rig.time.advance(0ms);
    REQUIRE(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.settle());
    rig.time.advance(0ms);
    CHECK(panel.cursor().keyed);
    CHECK(panel.cursor().time_text == before.time_text);
  }
  SECTION("a cancelled refresh") {
    hang = true;
    rig.details.retry();
    rig.time.advance(0ms);
    REQUIRE(rig.details.refreshing());
    rig.details.cancel();
    rig.time.advance(0ms);
    CHECK(panel.cursor() == before);
  }
  SECTION("not another range") {
    rig.query.chooseRange(0);  // 24 h
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    rig.time.advance(0ms);
    CHECK_FALSE(panel.cursor().shown);
  }
}

TEST_CASE("a later refresh moves the span and its zone table, not the window",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.set_zone("UTC");
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  const bool zoomed = GENERATE(true, false);
  CAPTURE(zoomed);
  if (zoomed) {
    chart.zoomAt(0.5, 0.25);
  }
  const auto window = mov::test::must(chart.viewport()).window();
  const auto table = chart.content().zone().covers();
  rig.time.advance(2h);
  rig.details.retry();
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  const auto now = test_now() + 2h;
  const auto span = mov::test::providers::span(now - 72h, now);
  CHECK((chart.content().span() == span));
  CHECK(chart.content().zone().covers().end() > table.end());
  // Zoomed, the same hours; else the whole of the new span.
  CHECK(
      (mov::test::must(chart.viewport()).window() == (zoomed ? window : span)));
}

TEST_CASE("another range is shown whole, with the same series hidden",
          "[app][details][chart]") {
  Rig rig{answer};
  show(rig, pensacola());
  const Chart& chart = *rig.details.chart();
  const ChartState left = leave_changed(rig);
  rig.query.chooseRange(0);  // 24 h
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(mov::test::must(chart.viewport()).at_full_span());
  CHECK((chart.content().span() ==
         mov::test::providers::span(test_now() - 24h, test_now())));
  CHECK(chart.visibility() == left.visible);
}

TEST_CASE("another station is a new chart", "[app][details][chart]") {
  Rig rig{answer};
  Chart& chart = *rig.details.chart();
  SECTION("a station") {
    show(rig, pensacola());
    (void)leave_changed(rig);
    rig.selection.select(buoy());
    // At once: never the old station's chart under the new one's name.
    CHECK(chart.content().series().empty());
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    CHECK(station_of(ready(rig).arrival) == buoy());
    CHECK(chart.content().series().front().owner == buoy());
  }
  SECTION("the first station again, after another whose data never came") {
    show(rig, pensacola());
    (void)leave_changed(rig);
    rig.selection.select(buoy());
    show(rig, pensacola());
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(at_first_sight(rig, chart));
}

TEST_CASE("another parameter shows the same hours, each series at its first",
          "[app][details][chart]") {
  Rig rig{answer};
  Chart& chart = *rig.details.chart();
  std::optional<core::TimeRange> window;
  SECTION("a product") {
    show(rig, pensacola());
    window = leave_changed(rig).viewport.window();
    rig.query.chooseProduct(1);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
  }
  SECTION("a buoy's column, without a fetch") {
    show(rig, buoy());
    chart.zoomAt(0.5, 0.25);
    chart.setVisible(0, false);
    window = mov::test::must(chart.viewport()).window();
    rig.query.chooseProduct(static_cast<int>(view::NdbcColumn::air_pressure));
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK((mov::test::must(chart.viewport()).window() == window));
  CHECK_FALSE(mov::test::must(chart.viewport()).at_full_span());
  CHECK(std::ranges::equal(ready(rig).shown->series().series,
                           chart.visibility(), {}, &view::ShownSeries::visible,
                           std::identity{}));
}

TEST_CASE("a cancelled fetch gives the chart back as it was left",
          "[app][details][chart]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.set_zone("UTC");
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  const ChartState left = leave_changed(rig);
  const auto shown = ready(rig).shown;
  hang = true;

  SECTION("the same units and zone: the same content, untouched") {
    const auto contents = count(chart, &Chart::contentChanged);
    rig.details.retry();
    rig.details.cancel();
    CHECK(ready(rig).shown == shown);
    CHECK(*contents == 0);
  }
  SECTION("another zone since: the same view of it, in that zone") {
    rig.details.retry();
    rig.set_zone("America/Chicago");
    rig.details.cancel();
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
    CHECK(chart.content().zone().clock_at(test_now()).offset == -5h);
  }
  SECTION("cancelled from the signal that cleared the chart") {
    // set_state is still showing Loading when the last data are installed: of
    // the same question, but for the datum there and back.
    bool cancel = true;
    QObject::connect(&chart, &Chart::contentChanged, &chart, [&] {
      if (std::exchange(cancel, false)) {
        rig.query.chooseDatum(1);
        rig.details.cancel();
      }
    });
    rig.query.chooseDatum(0);
    rig.time.advance(0ms);
    CHECK_FALSE(cancel);
    CHECK(rig.stat_values().size() == 3);
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(chart.content().series().size() == 3);
  CHECK(chart.state() == left);
}

// Its lines draw in from the left (decision 144).
TEST_CASE("data that a fetch brings for another subject are new to the chart",
          "[app][details][chart][debut]") {
  bool refuse = false;
  Rig rig{[&refuse](const HttpRequest& r) {
    return refuse
               ? json(bytes_of("io/coops/error_datum_not_at_station.json"), 400)
               : answer(r);
  }};
  rig.set_zone("UTC");
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  const int first = debut(rig);
  CHECK(chart.unseenDebuts() == QList<int>{first});
  chart.seeDebuts();
  CHECK(chart.unseenDebuts().isEmpty());

  SECTION("another station") { show(rig, river()); }
  SECTION("another product") {
    rig.query.chooseProduct(1);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
  }
  SECTION("another range") {
    rig.query.chooseRange(0);  // 24 h
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
  }
  SECTION("Retry after a failure") {
    refuse = true;
    rig.query.chooseDatum(0);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Failed);
    refuse = false;
    rig.details.retry();
    REQUIRE(rig.settle());
  }
  SECTION("the station again, after another one") {
    show(rig, river());
    show(rig, pensacola());
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(debut(rig) > first);
  CHECK(chart.unseenDebuts() == QList<int>{debut(rig)});
}

TEST_CASE("the same data in another form are not new to the chart",
          "[app][details][chart][debut]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.set_zone("UTC");
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  const int first = debut(rig);
  chart.seeDebuts();

  SECTION("other units") {
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  }
  SECTION("another zone") {
    rig.set_zone("America/Chicago");
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  }
  SECTION("another datum, though it is a fetch") {
    rig.query.chooseDatum(0);
    rig.time.advance(0ms);
    REQUIRE(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.settle());
  }
  SECTION("a later refresh") {
    rig.time.advance(2h);
    rig.details.retry();
    REQUIRE(rig.settle());
  }
  SECTION("a cancelled fetch") {
    hang = true;
    rig.details.retry();
    REQUIRE(rig.details.refreshing());
    rig.details.cancel();
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(debut(rig) == first);
  CHECK(chart.unseenDebuts().isEmpty());
}

TEST_CASE("a buoy's other column, already fetched, is not new to the chart",
          "[app][details][chart][debut]") {
  Rig rig{answer};
  show(rig, buoy());
  const int first = debut(rig);
  rig.query.chooseProduct(static_cast<int>(view::NdbcColumn::air_pressure));
  REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  CHECK(debut(rig) == first);
}

TEST_CASE("a closed panel's chart holds no content and runs no timer",
          "[app][details][chart]") {
  // A range that ends after now, so the chart follows the clock.
  Rig rig{[](const HttpRequest& r) {
    return mov::test::providers::coops_answer_until(r, test_now());
  }};
  rig.set_zone("UTC");
  const auto now = test_now().time_since_epoch().count();
  constexpr qint64 hour = 3'600'000;
  rig.selection.select(pensacola());
  REQUIRE(rig.query.setCustomRange(now - 2 * hour, now + 10 * hour) ==
          mov::app::Query::RangeOutcome::Accepted);
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  chart.panel()->setActive(true);
  (void)leave_changed(rig);
  rig.time.advance(1min);
  REQUIRE(rig.time.active_timers() > 0);
  const std::weak_ptr<const mov::app::Displayed> shown = ready(rig).shown;

  rig.selection.clear();
  CHECK(chart.content().series().empty());
  CHECK_FALSE(chart.viewport().has_value());
  CHECK(chart.description().isEmpty());
  // QML hides the card in the same turn.
  chart.panel()->setActive(false);
  rig.time.advance(0ms);
  CHECK_FALSE(chart.panel()->drawing().has_value());
  CHECK(rig.details.kind() == Details::Kind::Empty);
  CHECK(rig.time.active_timers() == 0);
  CHECK(mov::test::drive_until([&] { return shown.expired(); }, 30s));

  // The same station again is a new chart.
  show(rig, pensacola());
  CHECK(at_first_sight(rig, chart));
}

TEST_CASE("the minute moves now and remakes nothing", "[app][details][chart]") {
  Rig rig{[](const HttpRequest& r) {
    return mov::test::providers::coops_answer_until(r, test_now());
  }};
  rig.set_zone("UTC");
  const auto now = test_now().time_since_epoch().count();
  constexpr qint64 hour = 3'600'000;
  rig.selection.select(pensacola());
  REQUIRE(rig.query.setCustomRange(now - 2 * hour, now + 10 * hour) ==
          mov::app::Query::RangeOutcome::Accepted);
  show(rig, pensacola());
  const Chart& chart = *rig.details.chart();
  const auto contents = count(chart, &Chart::contentChanged);
  const auto minutes = count(chart, &Chart::nowChanged);
  const auto* const table = chart.content().zone().transitions().data();
  rig.time.advance(5min);
  CHECK(*minutes == 5);
  CHECK(*contents == 0);
  CHECK(chart.content().zone().transitions().data() == table);
}

TEST_CASE("a superseded display never reaches the chart",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.set_zone("UTC");
  show(rig, pensacola());
  Chart& chart = *rig.details.chart();
  GlobalPool pool{1};
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 30s));
  const auto contents = count(chart, &Chart::contentChanged);
  rig.display.chooseUnits(1);
  rig.display.chooseUnits(0);
  rig.display.chooseUnits(1);
  rig.set_zone("America/Chicago");
  // The user goes on with the chart shown meanwhile.
  const ChartState left = leave_changed(rig);
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
  CHECK(*contents == 1);
  CHECK(chart.state() == left);
  CHECK(chart.content().zone().clock_at(test_now()).offset == -5h);

  // One that is under way when the panel closes lands nowhere.
  pool.hold(1);
  rig.display.chooseUnits(0);
  rig.selection.clear();
  pool.release();
  rig.time.advance(0ms);
  // Its continuation is posted before its task ends, so this turn is later.
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      30s));
  bool later = false;
  QMetaObject::invokeMethod(
      &chart, [&later] { later = true; }, Qt::QueuedConnection);
  REQUIRE(mov::test::drive_until([&later] { return later; }, 30s));
  CHECK(chart.content().series().empty());
}

TEST_CASE("a slot may change the state while a display is shown",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.set_zone("UTC");
  Chart& chart = *rig.details.chart();
  // Whoever hears stateChanged finds the chart, the rows and the tiles of
  // the state of that moment.
  bool agree = true;
  QObject::connect(&rig.details, &Details::stateChanged, &chart, [&] {
    const bool shown = rig.details.kind() == Details::Kind::Ready;
    agree = agree and shown != chart.content().series().empty() and
            shown != rig.stat_values().isEmpty() and
            shown == (rig.details.series()->rowCount({}) > 0);
  });
  std::function<void()> once;
  QObject::connect(&chart, &Chart::contentChanged, &chart, [&] {
    if (not chart.content().series().empty() and once) {
      std::exchange(once, nullptr)();
    }
  });
  rig.select(pensacola());
  SECTION("another fetch") {
    once = [&rig] { rig.details.retry(); };
    REQUIRE(mov::test::drive_until([&] { return not once; }, 30s));
    // The display that called is shown whole while its data are refreshed.
    CHECK(rig.details.refreshing());
    CHECK(chart.content().series().size() == 3);
    REQUIRE(rig.settle());
    CHECK(landed(rig));
  }
  SECTION("other units") {
    once = [&rig] { rig.display.chooseUnits(1); };
    REQUIRE(mov::test::drive_until([&] { return not once; }, 30s));
    REQUIRE(mov::test::drive_until([&] { return landed(rig); }, 30s));
    CHECK(rig.stat_values().front() == QStringLiteral("1.0 ft"));
  }
  SECTION("the panel closed") {
    once = [&rig] { rig.selection.clear(); };
    REQUIRE(mov::test::drive_until([&] { return not once; }, 30s));
    CHECK(chart.content().series().empty());
    CHECK(rig.stat_values().isEmpty());
  }
  CHECK(agree);
}

TEST_CASE("a project station's chart spans its own samples",
          "[app][details][chart]") {
  Rig rig{answer};
  const view::LayerId id = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("gauges.imeds"));
  show(rig, view::ProjectStationRef{.layer = id, .station = 1});
  Chart& chart = *rig.details.chart();
  REQUIRE(chart.content().series().size() == 1);
  const auto times = chart.content().series().front().series->series().times();
  CHECK((chart.content().span() ==
         mov::test::providers::span(times.front(), times.back() + 1ms)));
  chart.setVisible(0, false);
  const auto left = chart.state();
  // No Loading between: the old display stays until the new one lands.
  const auto contents = count(chart, &Chart::contentChanged);
  rig.details.retry();
  REQUIRE(mov::test::drive_until([&] { return *contents == 1; }, 30s));
  CHECK(chart.state() == left);
}

TEST_CASE("NOAA's own answers for a range past now, on the chart",
          "[app][details][chart]") {
  // Decision 121, over the replies recorded on 2026-12-24 at 12:33 UTC
  // (tests/fixtures/io/coops/provenance.txt).
  const auto now =
      mov::test::providers::at(std::chrono::year{2026} / 12 / 24, 12h + 33min);
  std::string recorded;
  Rig rig{[&](const HttpRequest& r) {
            return r.url.query().contains(QStringLiteral("product=predictions"))
                       ? mov::test::providers::coops_answer_until(r, now)
                       : json(bytes_of(recorded));
          },
          true, now};
  rig.set_zone("UTC");
  rig.selection.select(pensacola());
  const auto fetch = [&](core::TimeRange range) {
    REQUIRE(rig.query.setCustomRange(range.begin().time_since_epoch().count(),
                                     range.end().time_since_epoch().count()) ==
            mov::app::Query::RangeOutcome::Accepted);
    show(rig, pensacola());
    CHECK((rig.details.chart()->content().span() == range));
    return rig.details.chart()->content().series();
  };
  SECTION("across now: the observations so far, the predictions to the end") {
    recorded = "io/coops/water_level_past_now.json";
    const auto range = mov::test::providers::span(now - 33min, now + 147min);
    const auto series = fetch(range);
    REQUIRE(series.size() == 3);
    const auto observed = series[0].series->series().times();
    CHECK(observed.size() == 5);
    CHECK(observed.back() == now - 9min);
    CHECK(series[1].series->series().times().back() == now + 87min);
    // The residual is where both are, so it ends with the observations.
    CHECK(series[2].series->series().times().back() <= observed.back());
  }
  SECTION("wholly after now: the predictions alone, and no failure") {
    recorded = "io/coops/water_level_after_now.json";
    const auto series =
        fetch(mov::test::providers::span(now + 687min, now + 1047min));
    REQUIRE(series.size() == 1);
    CHECK(series[0].label == QStringLiteral("Predicted"));
    CHECK(rig.details.chart()
              ->content()
              .panes(mov::app::PaneLayout::overlay)
              .size() == 1);
  }
}

// ---- A run and what stands beside it: composed, without a fetch
// --------------

namespace {

/// A series of `role`, two samples of 2020, on a chart as it is first shown.
[[nodiscard]] mov::app::ChartSeries line_of(
    view::SeriesRole role, std::size_t other, const view::StationRef& owner,
    const QString& label, core::Quantity quantity = core::Quantity::discharge) {
  const core::Time start = mov::test::providers::at(
      std::chrono::year{2020} / std::chrono::September / 14);
  auto series = core::TimeSeries::make(
      {start, start + 1h},
      {core::finite_or_missing(1.0), core::finite_or_missing(2.0)},
      core::SeriesMeta::make({.quantity = quantity}));
  REQUIRE(series.has_value());
  auto shown = std::make_shared<const view::ShownSeries>(
      view::ShownSeries::make(*std::move(series), role, other));
  const view::SeriesColor color = shown->color();
  return {.series = std::move(shown),
          .owner = owner,
          .color = color,
          .label = label};
}

[[nodiscard]] mov::app::ChartContent content_of(
    std::vector<mov::app::ChartSeries> series) {
  const core::Time start = mov::test::providers::at(
      std::chrono::year{2020} / std::chrono::September / 14);
  return mov::app::content_in_zone(
      std::move(series), QTimeZone::utc(),
      mov::test::providers::span(start, start + 1h));
}

}  // namespace

TEST_CASE("a run alone on its chart is named by what it is of",
          "[app][details][chart][composed]") {
  using enum view::SeriesRole;
  const view::StationRef run =
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0};
  const mov::app::ChartContent own =
      content_of({line_of(model, 0, run, QStringLiteral("Wind speed"))});
  const mov::app::RunLook look{
      .name = QStringLiteral("fort.72.nc"),
      .color = view::LayerColor{must(view::PaletteSlot::make(3))},
      .line = view::LineStyle::long_dashes};
  const auto beside = [&](std::vector<mov::app::ChartSeries> lines) {
    return mov::app::composed(
        {.own = own,
         .run = mov::app::ComparedRun{.series = 0, .look = look},
         .lines = std::move(lines),
         .before = {},
         .debut = std::nullopt,
         .late = {.serial = 7}});
  };
  const mov::app::ChartContent alone = beside({});
  const mov::app::ChartContent compared =
      beside({line_of(observed, 0, pensacola(), QStringLiteral("Observed"))});
  const mov::app::ChartSeries& before = alone.series().front();
  const mov::app::ChartSeries& after = compared.series().front();

  CHECK(before.label == QStringLiteral("Wind speed"));
  CHECK(before.color == look.color);
  CHECK(before.line == look.line);
  CHECK(after.label == look.name);
  CHECK(after.color == look.color);
  // It is the same line: one that was switched off stays off.
  CHECK(mov::app::kept_visibility(compared.series(), alone.series(), {false}) ==
        std::vector{false, true});
}

TEST_CASE("a run's compared series stands for it, whatever its color",
          "[app][details][chart][composed]") {
  using enum view::SeriesRole;
  const view::StationRef run =
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0};
  // Five series: the colors of a run's repeat after four.
  std::vector<mov::app::ChartSeries> five;
  five.reserve(5);
  for (std::size_t i = 0; i < 5; ++i) {
    five.push_back(line_of(model, i, run, QString::number(i)));
  }
  const mov::app::ChartContent own = content_of(five);
  REQUIRE(own.series()[0].color == own.series()[4].color);
  const mov::app::RunLook look{
      .name = QStringLiteral("Fine mesh"),
      .color = view::LayerColor{must(view::PaletteSlot::make(3))},
      .line = view::LineStyle::long_dashes};

  const mov::app::ChartContent made = mov::app::composed(
      {.own = own,
       .run = mov::app::ComparedRun{.series = 4, .look = look},
       .lines = {line_of(other, 0, river(), QStringLiteral("Discharge")),
                 line_of(observed, 0, pensacola(), QStringLiteral("Observed"))},
       .before = {},
       .debut = std::nullopt,
       .late = {.serial = 7}});
  const auto series = made.series();
  REQUIRE(series.size() == 7);
  CHECK(series[0].label == QStringLiteral("0"));
  CHECK(series[0].color == own.series()[0].color);
  CHECK(series[4].label == look.name);
  CHECK(series[4].color == look.color);
  CHECK(series[4].line == look.line);
  // The gauge's line has the color that the run has no use for, unless it has
  // one of its own.
  CHECK(series[5].color == own.series()[4].color);
  CHECK(series[6].color ==
        mov::app::ChartColor{view::series_color(observed, 0)});
  CHECK((made.span() == own.span()));
}

TEST_CASE("a line that comes later is drawn in, and one that was there not",
          "[app][details][chart][composed]") {
  const mov::app::Debut first{.serial = 1};
  const mov::app::Debut late{.serial = 9};
  const mov::app::ChartContent own =
      content_of({line_of(view::SeriesRole::observed, 0, pensacola(),
                          QStringLiteral("Observed"))})
          .with_debut(first);
  const auto one =
      line_of(view::SeriesRole::other, 0, river(), QStringLiteral("One"));
  const auto two =
      line_of(view::SeriesRole::other, 1, river(), QStringLiteral("Two"));
  const auto compose = [&](std::vector<mov::app::ChartSeries> lines,
                           std::span<const mov::app::ChartSeries> before) {
    return mov::app::composed({.own = own,
                               .run = std::nullopt,
                               .lines = std::move(lines),
                               .before = before,
                               .debut = first,
                               .late = late});
  };
  // With the station's own data: all at once.
  const mov::app::ChartContent at_once = compose({one}, {});
  CHECK(at_once.series()[1].debut == first);
  // Later: only the new one.
  const mov::app::ChartContent then = compose({one, two}, at_once.series());
  CHECK(then.series()[1].debut == first);
  CHECK(then.series()[2].debut == late);
  CHECK(then.series()[0].color == own.series()[0].color);
}
