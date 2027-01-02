// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's view-model (mov/app/details.hpp; docs/gui-design.md
// §4.4, §4.7, §8): state() for each of the selection fetch's outcomes, the
// display made on the pool and made again for other units and zones without
// a refetch, Cancel showing the last data again, and the projection QML
// reads (kind, header, messages, progress, the two list models).

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/file_type.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/display.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "saved_answer_support.hpp"

namespace {

using Catch::Approx;
using mov::app::Details;
using mov::app::FetchedArrival;
using mov::app::Ready;
using mov::test::GlobalPool;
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
using mov::test::providers::usgs_answer;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

using Rig = mov::test::app::DetailsRig;
using Role = mov::app::SeriesListModel::Role;

/// Days that ended 3 h ago: the providers keep what they fetched of them.
[[nodiscard]] core::Between long_over() {
  return {.range =
              mov::test::providers::span(test_now() - 27h, test_now() - 3h)};
}

}  // namespace

TEST_CASE("a gauge's data: Loading, then Ready with its series and tiles",
          "[app][details]") {
  Rig rig{answer};
  CHECK(std::holds_alternative<mov::app::Empty>(rig.details.state()));
  rig.select(pensacola());
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.loadingTitle() ==
        QStringLiteral("Fetching data from NOAA CO-OPS"));
  REQUIRE(rig.settle());
  const auto* ready = std::get_if<Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  CHECK(station_of(ready->arrival) == pensacola());
  const auto* const arrival = std::get_if<FetchedArrival>(&ready->arrival);
  REQUIRE(arrival != nullptr);
  CHECK(arrival->request == rig.query.request());
  CHECK(ready->inputs == rig.inputs());

  // The header.
  CHECK(rig.details.sourceName() == QStringLiteral("NOAA CO-OPS"));
  CHECK(rig.details.sourceToken() == QStringLiteral("noaa_coops"));
  CHECK(rig.details.stationName() == QStringLiteral("Pensacola"));
  CHECK(rig.details.stationId() == QStringLiteral("8729840"));
  CHECK(rig.details.stationType() == QStringLiteral("Water level"));
  CHECK(rig.details.position() == QStringLiteral("30.404° N, 87.211° W"));

  // Observed, predicted and their residual (hidden), at MSL.
  const mov::app::SeriesListModel& series = *rig.details.series();
  REQUIRE(series.rowCount({}) == 3);
  CHECK(rig.series_role(0, Role::LabelRole) == QStringLiteral("Observed"));
  CHECK(rig.series_role(1, Role::LabelRole) == QStringLiteral("Predicted"));
  CHECK(rig.series_role(2, Role::LabelRole) == QStringLiteral("Residual"));
  CHECK(rig.series_role(0, Role::UnitRole) == QStringLiteral("m"));
  CHECK(rig.series_role(0, Role::DatumRole) == QStringLiteral("MSL"));
  CHECK(rig.series_role(2, Role::DatumRole).isEmpty());
  // Observed, predicted, residual.
  const auto color = [](const QAbstractItemModel& model, int row, int role) {
    return model.data(model.index(row, 0), role).value<mov::app::ChartColor>();
  };
  CHECK(color(series, 1, Role::ColorRole) == mov::view::SeriesColor{1});
  CHECK(color(series, 2, Role::ColorRole) == mov::view::SeriesColor{2});
  const auto pattern = [&series](int row) {
    return static_cast<view::LinePattern>(
        series.data(series.index(row), Role::PatternRole).toInt());
  };
  CHECK(pattern(0) == view::LinePattern::solid);
  CHECK(pattern(1) == view::LinePattern::short_dashes);
  CHECK(pattern(2) == view::LinePattern::solid);
  const mov::app::StatListModel& tiles = *rig.details.stats();
  CHECK(color(tiles, 2, mov::app::StatListModel::ColorRole) ==
        mov::view::SeriesColor{2});
  CHECK(series.data(series.index(0), Role::VisibleRole).toBool());
  CHECK_FALSE(series.data(series.index(2), Role::VisibleRole).toBool());
  CHECK(rig.details.chart()->content().series().size() == 3);

  // As the gauge gives them, to a decimetre here.
  CHECK(rig.stat_values() == QStringList{QStringLiteral("0.3 m"),
                                         QStringLiteral("0.3 m"),
                                         QStringLiteral("0.0 m")});
  CHECK(rig.details.seriesTitle() == QStringLiteral("Water level"));
  CHECK(rig.details.unitLine() == QStringLiteral("m above MSL"));
  CHECK(rig.details.summary() == QStringLiteral("3 values · 6-min interval"));
  CHECK_FALSE(rig.details.canRetry());
  CHECK(rig.details.messageTitle().isEmpty());

  // The fetch's age, worded again as time passes.
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated just now"));
  int aged = 0;
  QObject::connect(&rig.details, &Details::fetchAgeChanged, [&] { ++aged; });
  rig.time.advance(5min);
  CHECK(aged > 0);
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 5 min ago"));
  rig.time.advance(2h);
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 2 h ago"));
  rig.time.advance(std::chrono::days{3});
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 3 days ago"));
}

TEST_CASE("data that the providers had kept are as old as they are",
          "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  mov::test::app::choose_range(rig, long_over());
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  rig.select(buoy());
  REQUIRE(rig.settle());
  const std::size_t sent = rig.sent();
  // The Network's clock runs on by itself while the first fetch does.
  rig.time.advance(1h + 10min);
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  REQUIRE(rig.sent() == sent);
  CHECK(rig.details.fetchAge() == "Updated 1 h ago");
}

TEST_CASE("a water level range past now is predictions past the observations",
          "[app][details]") {
  // Decision 121.
  Rig rig{[](const HttpRequest& r) {
    return mov::test::providers::coops_answer_until(r, test_now());
  }};
  rig.set_zone("UTC");
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const qint64 now = test_now().time_since_epoch().count();
  constexpr qint64 hour = 3'600'000;
  const auto fetch = [&](qint64 begin, qint64 end) {
    REQUIRE(rig.query.setCustomRange(begin, end) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
  };

  SECTION("straddling now") {
    fetch(now - 2 * hour, now + 10 * hour);
    REQUIRE(rig.details.series()->rowCount({}) == 3);
    // Hourly, the end not included: three observed up to now, twelve
    // predicted, the residual only where both are.
    CHECK(rig.stat_values() == QStringList{QStringLiteral("0.2 m"),
                                           QStringLiteral("1.1 m"),
                                           QStringLiteral("0.0 m")});
    const auto series = rig.details.chart()->content().series();
    CHECK(series[0].series->series().size() == 3);
    CHECK(series[1].series->series().size() == 12);
    CHECK(series[2].series->series().size() == 3);
  }
  SECTION("wholly after now: predictions, and no error") {
    fetch(now + 24 * hour, now + 30 * hour);
    REQUIRE(rig.details.series()->rowCount({}) == 1);
    CHECK(rig.series_role(0, Role::LabelRole) == QStringLiteral("Predicted"));
    CHECK(rig.details.messageTitle().isEmpty());
    CHECK(rig.stat_values().first() == QStringLiteral("0.5 m"));
  }
}

TEST_CASE("NDBC and USGS data are displayed", "[app][details]") {
  Rig rig{answer};
  SECTION("a buoy: its shown column, with highest, lowest and mean") {
    rig.select(buoy());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(rig.details.series()->rowCount({}) == 1);
    CHECK(rig.details.stats()->rowCount({}) == 3);
    CHECK(rig.details.sourceName() == QStringLiteral("NDBC"));
    // Not in the rig's catalogs: the id stands for the name.
    CHECK(rig.details.stationName() == QStringLiteral("41002"));
    CHECK(rig.details.position().isEmpty());
  }
  SECTION("a river: the series adopted") {
    rig.select(river());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(rig.details.series()->rowCount({}) == 1);
    CHECK_FALSE(rig.series_role(0, Role::UnitRole).isEmpty());
    CHECK_FALSE(rig.details.seriesTitle().isEmpty());
  }
}

TEST_CASE("units and zone are displayed again without a refetch",
          "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  const std::size_t sent = rig.sent();
  const auto raw = source_of(std::get<Ready>(rig.details.state()).arrival);
  // The residual shown: a visibility kept across the units change.
  rig.details.series()->setVisible(2, true);

  rig.display.chooseUnits(1);  // English
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.series_role(0, Role::UnitRole) == QStringLiteral("ft");
      },
      10s));
  CHECK(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.stat_values().front() == QStringLiteral("1.0 ft"));
  CHECK(rig.details.unitLine() == QStringLiteral("ft above MSL"));
  CHECK(source_of(std::get<Ready>(rig.details.state()).arrival) == raw);
  const mov::app::SeriesListModel& series = *rig.details.series();
  CHECK(series.data(series.index(2), Role::VisibleRole).toBool());

  const auto when = [&rig] {
    const mov::app::StatListModel& stats = *rig.details.stats();
    return stats.data(stats.index(0), mov::app::StatListModel::WhenRole)
        .toString();
  };
  rig.set_zone("UTC");
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::get<Ready>(rig.details.state()).inputs == rig.inputs();
      },
      10s));
  const QString in_utc = when();
  rig.set_zone("America/Chicago");  // five hours behind in October
  REQUIRE(mov::test::drive_until([&] { return when() != in_utc; }, 10s));
  CHECK(rig.sent() == sent);
}

TEST_CASE("a zone change keeps the series shown; a unit change makes new ones",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  // Whether the display on screen is in the units and zone chosen.
  const auto landed = [&rig] {
    return std::get<Ready>(rig.details.state()).inputs == rig.inputs();
  };
  const auto shown = [&rig] {
    return std::get<Ready>(rig.details.state()).shown;
  };
  rig.set_zone("UTC");
  REQUIRE(mov::test::drive_until(landed, 10s));
  // Held, so that nothing made later can have its address.
  const std::shared_ptr<const mov::app::Displayed> in_utc = shown();
  REQUIRE(in_utc->series().series.size() == 3);

  SECTION("the zone alone: the same series, worded again") {
    rig.set_zone("America/Chicago");
    REQUIRE(mov::test::drive_until(landed, 10s));
    CHECK(shown()->shared() == in_utc->shared());
    CHECK(shown()->text().tiles.front().when !=
          in_utc->text().tiles.front().when);
    CHECK(shown()->text().summary == in_utc->text().summary);
    CHECK(rig.details.chart()->content().series().front().series.get() ==
          in_utc->series().series.data());
  }
  SECTION("the units: new series, each with the drawing of its values") {
    rig.display.chooseUnits(1);  // English
    REQUIRE(mov::test::drive_until(landed, 10s));
    CHECK(shown()->shared() != in_utc->shared());
    const view::ShownSeries& observed = shown()->series().series.front();
    const view::PlotSeries& in_metres = in_utc->series().series.front().plot();
    REQUIRE_FALSE(observed.plot().empty());
    REQUIRE_FALSE(in_metres.empty());
    CHECK(observed.plot().values().front() ==
          Approx(in_metres.values().front() / 0.3048));
    CHECK(observed.plot() == view::PlotSeries::make(observed.series()));
  }
  SECTION("the zone, then the units before it landed: neither is lost") {
    rig.set_zone("America/Chicago");
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until(landed, 10s));
    CHECK(shown()->shared() != in_utc->shared());
    CHECK(rig.series_role(0, Role::UnitRole) == QStringLiteral("ft"));
    CHECK(shown()->text().tiles.front().when !=
          in_utc->text().tiles.front().when);
  }
  SECTION("a retry derives again") {
    rig.details.retry();
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(shown()->shared() != in_utc->shared());
  }
}

TEST_CASE("a display shares, awaits or derives its series",
          "[app][details][chart]") {
  auto layer = mov::app::build_station_content(
      view::LayerId{1}, mov::io::FileType::imeds,
      mov::test::app::imeds_table("io/imeds/msl_small.imeds"));
  REQUIRE(layer);
  // A second read of the same file: equal data, another source.
  auto reread = mov::app::build_station_content(
      view::LayerId{1}, mov::io::FileType::imeds,
      mov::test::app::imeds_table("io/imeds/msl_small.imeds"));
  REQUIRE(reread);
  const mov::app::Derivation shown{
      .source = mov::test::app::series_as_read(*layer, 0),
      .inputs = {.units = mov::core::UnitSystem::metric,
                 .column = std::nullopt}};
  const auto with = [&shown](auto change) {
    mov::app::Derivation d = shown;
    change(d);
    return d;
  };
  const std::vector<mov::app::Derivation> others{
      with([&](auto& d) {
        d.source = mov::test::app::series_as_read(*reread, 0);
      }),
      with([&](auto& d) {
        d.source = mov::test::app::series_as_read(*layer, 1);
      }),
      with([&](auto& d) {
        auto raised = mov::test::app::series_as_read(*layer, 0);
        auto fields = raised.settings.fields();
        fields.later = std::chrono::hours{1};
        raised.settings = core::SeriesSettings::make((*layer)->table->schema(),
                                                     std::move(fields))
                              .value();
        d.source = std::move(raised);
      }),
      with([](auto& d) { d.inputs.units = mov::core::UnitSystem::english; }),
      with([](auto& d) { d.inputs.column = view::NdbcColumn::air_pressure; })};
  const mov::app::DerivedSeries held{.of = shown,
                                     .series = mov::app::derive_series(shown)};
  using Plan = std::optional<mov::app::SeriesFrom>;
  const auto shares = [&held](const Plan& plan) {
    const auto* share =
        plan ? std::get_if<mov::app::ShareSeries>(&*plan) : nullptr;
    return share != nullptr and share->series == held.series;
  };
  const auto awaits = [](const Plan& plan) { return not plan; };
  const auto derives = [](const Plan& plan) {
    return plan and std::holds_alternative<mov::app::Derivation>(*plan);
  };
  using mov::app::series_plan;
  // The same derivation (the zone, which it does not hold, may differ).
  CHECK(shares(series_plan(shown, held, std::nullopt)));
  CHECK(awaits(series_plan(shown, std::nullopt, shown)));
  // At hand and under way: at hand.
  CHECK(shares(series_plan(shown, held, shown)));
  CHECK(derives(series_plan(shown, std::nullopt, std::nullopt)));
  // Another fetch, station, unit system or column shares nothing.
  for (std::size_t i = 0; i < others.size(); ++i) {
    CAPTURE(i);
    CHECK(derives(series_plan(others[i], held, std::nullopt)));
    CHECK(derives(series_plan(others[i], held, shown)));
    CHECK(derives(series_plan(shown, std::nullopt, others[i])));
    // Units under way beside the series shown.
    CHECK(awaits(series_plan(others[i], held, others[i])));
    CHECK(shares(series_plan(shown, held, others[i])));
  }
  // The zone is no part of a derivation.
  view::DisplayChoice in_utc;
  in_utc.zone = *view::ZoneId::make("UTC");
  CHECK(mov::app::derivation_inputs({.choice = in_utc, .column = {}}) ==
        mov::app::derivation_inputs(
            {.choice = view::DisplayChoice{}, .column = {}}));
}

TEST_CASE("Details' pool work: series derived once, freed off this thread",
          "[app][details][chart]") {
  Rig rig{answer};
  rig.set_zone("UTC");
  const view::LayerId id = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("gauges.imeds"));
  const auto landed = [&rig] {
    const auto* const ready = std::get_if<Ready>(&rig.details.state());
    return ready != nullptr and ready->inputs == rig.inputs();
  };
  // What the display says and holds, made anew in the inputs now.
  const auto check_shown = [&rig] {
    const auto& ready = std::get<Ready>(rig.details.state());
    const mov::app::Displayed anew = mov::app::derive_display(
        {.source = source_of(ready.arrival),
         .inputs = mov::app::derivation_inputs(ready.inputs)},
        {.owner = station_of(ready.arrival),
         .requested = requested_of(ready.arrival),
         .zone = rig.display.time_zone(),
         .now = rig.time.now()});
    CHECK(ready.shown->series() == anew.series());
    CHECK(ready.shown->text().tiles == anew.text().tiles);
  };
  GlobalPool pool{1};
  const auto hold = [&pool] {
    pool.hold(1);
    return mov::test::drive_until([&] { return pool.holding() == 1; }, 30s);
  };

  SECTION("while Loading") {
    REQUIRE(hold());
    rig.selection.select(view::ProjectStationRef{.layer = id, .station = 1});
    rig.time.advance(0ms);
    REQUIRE(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.details.series_derived() == 1);  // queued behind the held
    rig.set_zone("America/Chicago");
    pool.release();
    REQUIRE(mov::test::drive_until(landed, 30s));
    CHECK(rig.details.series_derived() == 1);
    check_shown();
  }
  SECTION("after the units, which are still under way") {
    rig.selection.select(view::ProjectStationRef{.layer = id, .station = 1});
    rig.time.advance(0ms);
    REQUIRE(mov::test::drive_until(landed, 30s));
    REQUIRE(rig.details.series_derived() == 1);
    REQUIRE(hold());
    rig.display.chooseUnits(1);  // English
    rig.set_zone("America/Chicago");
    rig.set_zone("UTC");
    rig.set_zone("America/Chicago");
    CHECK_FALSE(landed());
    pool.release();
    REQUIRE(mov::test::drive_until(landed, 30s));
    CHECK(rig.details.series_derived() == 2);  // the English series, once
    check_shown();
  }
  SECTION("a replaced display is freed on the pool, not on this thread") {
    rig.selection.select(view::ProjectStationRef{.layer = id, .station = 1});
    rig.time.advance(0ms);
    REQUIRE(mov::test::drive_until(landed, 30s));
    const std::weak_ptr<const mov::app::Displayed> old =
        std::get<Ready>(rig.details.state()).shown;
    // Inside install(), before it drops the old one: what it queues waits.
    QObject::connect(rig.details.series(), &QAbstractItemModel::modelReset,
                     rig.details.series(), [&pool] { pool.hold(1); });
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until(landed, 30s));
    CHECK_FALSE(old.expired());
    pool.release();
    CHECK(mov::test::drive_until([&old] { return old.expired(); }, 30s));
  }
}

TEST_CASE("the footer words the interval of the times, not the line's step",
          "[app][details][chart]") {
  // One value among Missing samples every six minutes: no line to step
  // along (PlotSeries::step), but a cadence.
  const mov::core::Time t0{
      std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};
  const mov::core::Sample missing{mov::core::Missing{}};
  auto made = mov::core::TimeSeries::make(
      {t0, t0 + 6min, t0 + 12min},
      {missing, mov::core::finite_or_missing(1.0), missing},
      mov::core::SeriesMeta{});
  REQUIRE(made.has_value());
  const auto series = std::make_shared<const view::DisplayedSeries>(
      view::display_series({{.series = *std::move(made),
                             .role = view::InputRole::other,
                             .surface = std::nullopt}},
                           mov::core::UnitSystem::metric));
  REQUIRE_FALSE(series->series.front().plot().step().has_value());
  const mov::app::Displayed shown =
      mov::app::worded(series, {.owner = pensacola(),
                                .requested = {},
                                .zone = QTimeZone::utc(),
                                .now = t0});
  CHECK(shown.text().summary == QStringLiteral("1 value · 6-min interval"));
  CHECK(shown.shared() == series);
}

TEST_CASE("a tile's value has its series' digits, and its time no doubt",
          "[app][details]") {
  using mov::core::Time;
  using std::chrono::sys_days;
  const QTimeZone chicago{QByteArrayLiteral("America/Chicago")};
  const Time now{sys_days{std::chrono::year{2026} / 12 / 26} + 12h};
  // The highest of two samples, at `at`, on 26 December 2026.
  const auto highest = [&](Time at, double value) {
    auto made = mov::core::TimeSeries::make(
        {at, at + 1h},
        {mov::core::finite_or_missing(value), mov::core::finite_or_missing(0)},
        mov::core::SeriesMeta{});
    REQUIRE(made.has_value());
    const mov::app::Displayed shown = mov::app::worded(
        std::make_shared<const view::DisplayedSeries>(
            view::display_series({{.series = *std::move(made),
                                   .role = view::InputRole::other,
                                   .surface = std::nullopt}},
                                 mov::core::UnitSystem::metric)),
        {.owner = pensacola(), .requested = {}, .zone = chicago, .now = now});
    return shown.text().tiles.front();
  };
  // Clocks were set back on 1 November 2026 at 07:00 UTC.
  const Time summer{sys_days{std::chrono::year{2026} / 11 / 1} + 6h + 30min};
  CHECK(highest(summer - 1h, 1).when == QStringLiteral("Nov 1, 00:30"));
  CHECK(highest(summer, 1).when == QStringLiteral("Nov 1, 01:30 CDT"));
  CHECK(highest(summer + 1h, 1).when == QStringLiteral("Nov 1, 01:30 CST"));
  CHECK(highest(summer + 2h, 1).when == QStringLiteral("Nov 1, 02:30"));
  // Another year, as it is in the zone: New Year is at 06:00 UTC there.
  const Time new_year{sys_days{std::chrono::year{2026} / 1 / 1} + 6h};
  CHECK(highest(new_year, 1).when == QStringLiteral("Jan 1, 00:00"));
  CHECK(highest(new_year - 1h, 1).when ==
        QStringLiteral("Dec 31, 2025, 23:00"));
  const Time storm{sys_days{std::chrono::year{2008} / 11 / 2} + 6h + 30min};
  CHECK(highest(storm, 1).when == QStringLiteral("Nov 2, 2008, 01:30 CDT"));

  CHECK(highest(storm, 0.589).value == QStringLiteral("0.589"));
  CHECK(highest(storm, 0.004).value == QStringLiteral("0.004"));
  CHECK(highest(storm, 123).value == QStringLiteral("123"));
}

TEST_CASE("units changed while the series are displayed: shown in them",
          "[app][details]") {
  Rig rig{answer};
  // Right after the outcome: the display under way, unless the pool
  // finished it before its continuation was attached (then it ran at once).
  QObject::connect(&rig.fetch, &mov::app::SelectionFetch::outcome,
                   [&rig](mov::app::FetchGeneration,
                          const mov::app::SelectionOutcome& outcome) {
                     if (std::holds_alternative<mov::app::Fetched>(outcome)) {
                       rig.display.chooseUnits(1);
                     }
                   });
  rig.select(pensacola());
  // Ready may come first in the old units, when the pool was that quick.
  REQUIRE(mov::test::drive_until(
      [&rig] {
        const auto* const ready = std::get_if<Ready>(&rig.details.state());
        return ready != nullptr and ready->inputs == rig.inputs();
      },
      30s));
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.series_role(0, Role::UnitRole) == QStringLiteral("ft"));
}

TEST_CASE("an NDBC column is displayed without a refetch", "[app][details]") {
  const auto quantity = [](Rig& rig) { return rig.details.seriesTitle(); };
  const auto choose_pressure = [](Rig& rig) {
    rig.query.chooseProduct(
        static_cast<int>(mov::view::NdbcColumn::air_pressure));
  };
  SECTION("at Ready") {
    Rig rig{answer};
    rig.select(buoy());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(quantity(rig) == QStringLiteral("Wind speed"));
    const std::size_t sent = rig.sent();
    choose_pressure(rig);
    REQUIRE(mov::test::drive_until(
        [&] { return quantity(rig) == QStringLiteral("Air pressure"); }, 10s));
    CHECK(rig.sent() == sent);
    CHECK(std::get<Ready>(rig.details.state()).inputs.column ==
          view::NdbcColumn::air_pressure);
  }
  SECTION("while the fetch's series are displayed") {
    Rig rig{answer};
    QObject::connect(
        &rig.fetch, &mov::app::SelectionFetch::outcome,
        [&rig, &choose_pressure](mov::app::FetchGeneration,
                                 const mov::app::SelectionOutcome& outcome) {
          if (std::holds_alternative<mov::app::Fetched>(outcome)) {
            choose_pressure(rig);
          }
        });
    rig.select(buoy());
    // The pool may be done before the choice: then wind shows first.
    REQUIRE(mov::test::drive_until(
        [&] { return quantity(rig) == QStringLiteral("Air pressure"); }, 10s));
    CHECK(rig.details.kind() == Details::Kind::Ready);
  }
  SECTION("on Cancel: the same fetch, its data in the column") {
    bool hang = false;
    Rig rig{[&hang](const HttpRequest& r) {
      return hang ? FakeResponse{.when = Hang{}} : answer(r);
    }};
    rig.select(buoy());
    REQUIRE(rig.settle());
    hang = true;
    rig.details.retry();
    choose_pressure(rig);
    rig.details.cancel();
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    REQUIRE(mov::test::drive_until(
        [&] { return quantity(rig) == QStringLiteral("Air pressure"); }, 10s));
  }
}

TEST_CASE("each outcome's state and its words", "[app][details]") {
  SECTION("nothing selected, or a station of a layer gone: Empty") {
    Rig rig{answer};
    rig.select(
        view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
    CHECK(rig.details.kind() == Details::Kind::Empty);
    CHECK(rig.details.sourceName().isEmpty());
    CHECK_FALSE(rig.details.messageTitle().isEmpty());
    rig.selection.clear();
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Empty);
  }
  SECTION("a CO-OPS station without a catalog: Unlisted") {
    Rig rig{answer, false};
    rig.select(pensacola());
    CHECK(rig.details.kind() == Details::Kind::Unlisted);
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("The NOAA CO-OPS station list is still loading."));
    CHECK_FALSE(rig.details.canRetry());
    // No catalog: the id names the station.
    CHECK(rig.details.stationName() == QStringLiteral("8729840"));
    CHECK(rig.details.stationType().isEmpty());
  }
  SECTION("a site without continuous series: NotOffered") {
    Rig rig{[](const HttpRequest& r) { return usgs_answer(r, false); }};
    rig.select(river());
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::NotOffered);
    CHECK_FALSE(rig.details.messageTitle().isEmpty());
    CHECK_FALSE(rig.details.canRetry());
    CHECK(rig.details.refreshNote() == "No data are shown");
  }
  SECTION("a refused request: Failed, then Retry") {
    bool refuse = true;
    Rig rig{[&refuse](const HttpRequest& r) {
      return refuse ? json(bytes_of("io/coops/error_datum_not_at_station.json"),
                           400)
                    : answer(r);
    }};
    rig.select(pensacola());
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::Failed);
    CHECK(rig.details.canRetry());
    CHECK(rig.details.refreshNote().isEmpty());  // Refresh is a Retry then
    // Plain words first; the account behind the disclosure.
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("NOAA CO-OPS couldn't provide this data."));
    CHECK_FALSE(rig.details.messageDetails().isEmpty());
    CHECK(rig.details.series()->rowCount({}) == 0);
    refuse = false;
    if (GENERATE(false, true)) {
      rig.details.refresh();
    } else {
      rig.details.retry();
    }
    CHECK(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::Ready);
  }
  SECTION("no progress for the stall timeout: Stalled") {
    Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
    rig.select(buoy());
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 10s));
    CHECK(rig.details.kind() == Details::Kind::Loading);
    CHECK(rig.details.progressText() == QStringLiteral("Starting"));
    rig.time.advance(mov::app::SelectionFetch::stall_timeout);
    CHECK(rig.details.kind() == Details::Kind::Stalled);
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("NDBC stopped sending data."));
    CHECK(rig.details.canRetry());
  }
  SECTION("Cancel without data shown before: Cancelled") {
    Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
    rig.select(buoy());
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Cancelled);
    CHECK(rig.details.messageTitle() == QStringLiteral("Download stopped."));
    CHECK(rig.details.canRetry());
  }
}

TEST_CASE("Cancel shows the last data again when they are the query's",
          "[app][details]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const auto shown = std::get<Ready>(rig.details.state()).shown;
  hang = true;

  SECTION("the same station and query: the data again, as they were") {
    rig.details.series()->setVisible(2, true);  // the residual
    rig.details.retry();
    CHECK(rig.details.refreshing());
    rig.details.cancel();
    CHECK_FALSE(rig.details.refreshing());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(std::get<Ready>(rig.details.state()).shown == shown);
    const mov::app::SeriesListModel& series = *rig.details.series();
    CHECK(series.rowCount({}) == 3);
    CHECK(series.data(series.index(2), Role::VisibleRole).toBool());
  }
  SECTION("in other units since: the data again, displayed anew") {
    rig.details.retry();
    rig.display.chooseUnits(1);
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Ready);
    REQUIRE(mov::test::drive_until(
        [&] {
          return rig.series_role(0, Role::UnitRole) == QStringLiteral("ft");
        },
        10s));
  }
  SECTION("another range: Cancelled") {
    rig.query.chooseRange(0);  // 24 h
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Loading);
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Cancelled);
  }
}

// ---- Refresh ----

TEST_CASE("a refresh keeps the data until newer ones are here",
          "[app][details][refresh]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  CHECK(rig.details.refreshNote() == "No data are shown");
  rig.select(pensacola());
  CHECK(rig.details.refreshNote() == "Data are on their way");
  REQUIRE(rig.settle());
  CHECK(rig.details.refreshNote().isEmpty());
  const auto shown = std::get<Ready>(rig.details.state()).shown;
  const std::size_t sent = rig.sent();
  const auto requested = [&rig] {
    return requested_of(std::get<Ready>(rig.details.state()).arrival);
  };
  const auto before = requested();
  bool stayed = true;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    stayed = stayed and rig.details.kind() == Details::Kind::Ready;
  });
  hang = true;
  rig.time.advance(1h);

  rig.details.refresh();
  CHECK(rig.details.refreshing());
  CHECK(std::get<Ready>(rig.details.state()).shown == shown);
  CHECK(rig.details.progressText() == "Starting");
  CHECK(rig.details.refreshNote() == "Data are on their way");
  REQUIRE(
      mov::test::drive_until([&] { return rig.details.progressKnown(); }, 10s));
  // Again, as a double click would: there is one fetch.
  const auto generation = rig.fetch.generation();
  rig.details.refresh();
  CHECK(rig.fetch.generation() == generation);
  REQUIRE(mov::test::drive_until(
      [&] {
        std::ignore = rig.fake.transport->complete_all(answer);
        return not rig.details.refreshing();
      },
      30s));
  CHECK(stayed);
  CHECK(rig.sent() == 2 * sent);
  CHECK(std::get<Ready>(rig.details.state()).shown != shown);
  // "The latest 3 days" are those until now.
  CHECK(before != requested());
  CHECK(requested() ==
        core::range_at(rig.query.request().range, rig.time.now()));
  CHECK(rig.details.progressText().isEmpty());
  CHECK(rig.details.notRefreshed().isEmpty());
}

TEST_CASE("a refresh in vain keeps the data and says why",
          "[app][details][refresh]") {
  enum class Then : std::uint8_t { answers, refuses, hangs };
  Then then = Then::answers;
  Rig rig{[&then](const HttpRequest& r) {
    switch (then) {
      case Then::refuses:
        return json(bytes_of("io/coops/error_datum_not_at_station.json"), 400);
      case Then::hangs:
        return FakeResponse{.when = Hang{}};
      case Then::answers:
        break;
    }
    return answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const auto shown = std::get<Ready>(rig.details.state()).shown;
  SECTION("it is refused") {
    then = Then::refuses;
    rig.details.refresh();
    REQUIRE(rig.settle());
    CHECK(rig.details.notRefreshed() ==
          "Not refreshed: NOAA CO-OPS couldn't provide this data.");
    CHECK(rig.details.severity() == mov::app::Severity::Level::Failure);
    CHECK_FALSE(rig.details.canRetry());  // Refresh is there
  }
  SECTION("nothing comes") {
    then = Then::hangs;
    rig.details.refresh();
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 10s));
    rig.time.advance(mov::app::SelectionFetch::stall_timeout);
    REQUIRE(rig.settle());
    CHECK(rig.details.notRefreshed() ==
          "Not refreshed: NOAA CO-OPS stopped sending data.");
  }
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(std::get<Ready>(rig.details.state()).shown == shown);
  CHECK(rig.details.refreshNote().isEmpty());
  // It is said still of the same data in other units, and no more of others.
  rig.display.chooseUnits(1);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.series_role(0, Role::UnitRole) == "ft"; }, 10s));
  CHECK_FALSE(rig.details.notRefreshed().isEmpty());
  then = Then::answers;
  rig.select(buoy());
  CHECK(rig.details.notRefreshed().isEmpty());
}

namespace {

/// A rig, and a second Details whose display of the data that come next waits
/// for the pool's one thread from `hold = true` until pool.release(). The
/// thread is taken in a slot that hears of the outcome before `details` does,
/// and not sooner: the fetch needs the pool as well.
struct HeldDisplay {
  explicit HeldDisplay(mov::test::providers::FakeTransport::Script script)
      : rig{std::move(script)} {}

  [[nodiscard]] bool settle() {
    return rig.settle() and
           mov::test::drive_until(
               [this] {
                 return details.kind() != Details::Kind::Loading and
                        not details.refreshing();
               },
               30s);
  }

  GlobalPool pool{1};
  Rig rig;
  bool hold = false;
  QObject context;
  QMetaObject::Connection first = QObject::connect(
      &rig.fetch, &mov::app::SelectionFetch::outcome, &context, [this] {
        if (std::exchange(hold, false)) {
          pool.hold(1);
        }
      });
  mov::app::ModelComparison comparison{{.pairs = rig.pairs,
                                        .layers = rig.projects,
                                        .query = rig.query,
                                        .saved = rig.saved},
                                       rig.providers.refs(),
                                       rig.time,
                                       rig.time};
  Details details{
      {.selection = rig.selection,
       .query = rig.query,
       .display = rig.display,
       .comparison = comparison},
      rig.fetch,
      {.catalogs = rig.layers, .projects = rig.projects, .answers = &rig.saved},
      rig.time,
      rig.time,
      rig.time};
};

}  // namespace

TEST_CASE("Cancel ends a refresh whose data wait for their display",
          "[app][details][refresh][saved_answers]") {
  HeldDisplay held{answer};
  Rig& rig = held.rig;
  Details& details = held.details;
  rig.select(pensacola());
  REQUIRE(held.settle());
  const bool saved = GENERATE(false, true);
  CAPTURE(saved);
  if (saved) {
    rig.saved.replace({mov::test::app::kept_by(rig)});
    rig.time.advance(0ms);
    REQUIRE(held.settle());
  }
  const auto fetched = [&details] {
    return std::get<FetchedArrival>(std::get<Ready>(details.state()).arrival)
        .fetched;
  };
  const core::Time came = fetched();

  rig.time.advance(1h);
  held.hold = true;
  details.refresh();
  REQUIRE(
      mov::test::drive_until([&] { return held.pool.holding() == 1; }, 30s));
  REQUIRE(not rig.fetch.loading());
  CHECK(details.refreshing());
  details.cancel();
  CHECK_FALSE(details.refreshing());
  CHECK(details.notRefreshed().isEmpty());
  CHECK(details.refreshNote().isEmpty());
  held.pool.release();
  // The display of the newer ones is made before this one, and not shown.
  rig.display.chooseUnits(1);
  REQUIRE(mov::test::drive_until(
      [&] { return std::get<Ready>(details.state()).inputs == rig.inputs(); },
      10s));
  CHECK(fetched() == came);

  // But they came: no saved answer follows them.
  rig.select(buoy());
  REQUIRE(held.settle());
  rig.select(pensacola());
  REQUIRE(held.settle());
  CHECK(fetched() == rig.time.now());
}

TEST_CASE("Cancel after the newer data are shown changes nothing",
          "[app][details][refresh]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  rig.time.advance(1h);
  rig.details.refresh();
  REQUIRE(rig.settle());
  const auto shown = std::get<Ready>(rig.details.state()).shown;
  int told = 0;
  QObject::connect(&rig.details, &Details::stateChanged, [&] { ++told; });
  rig.details.cancel();
  rig.time.advance(0ms);
  CHECK(told == 0);
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(std::get<Ready>(rig.details.state()).shown == shown);
  CHECK(rig.details.fetchAge() == "Updated just now");
  CHECK(rig.details.notRefreshed().isEmpty());
}

TEST_CASE("a refresh ends when another question can't be asked",
          "[app][details][refresh]") {
  using mov::test::app::Coops;
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) {
    return late ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  const auto install = [&rig](std::string_view capabilities) {
    rig.layers.install<Coops>(mov::test::app::layer_of<Coops>(
        mov::test::app::catalog_of<Coops>(mov::test::app::catalog_text(
            "noaa_coops",
            std::format(
                R"({{"id": "8729840", "name": "Pensacola", "lon": -87.2112,
                     "lat": 30.4044, "coops": {}}})",
                capabilities)))));
  };
  rig.select(pensacola());
  REQUIRE(rig.settle());
  late = true;
  rig.details.refresh();
  REQUIRE(rig.details.refreshing());
  SECTION("the same one: the data stay") {
    install("{}");
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Ready);
    CHECK(rig.details.notRefreshed() ==
          "Not refreshed: NOAA CO-OPS offers no data for this station.");
  }
  SECTION("another product, and then none at all") {
    install(R"({"predictions": "any_interval"})");
    install("{}");
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Unlisted);
    CHECK(rig.details.notRefreshed().isEmpty());
  }
  CHECK_FALSE(rig.details.refreshing());
}

TEST_CASE("units changed during a refresh are of both displays",
          "[app][details][refresh]") {
  bool hang = false;
  HeldDisplay held{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  Rig& rig = held.rig;
  Details& details = held.details;
  rig.select(pensacola());
  REQUIRE(held.settle());
  hang = true;
  details.refresh();
  rig.display.chooseUnits(1);
  const auto unit = [&details] {
    const mov::app::SeriesListModel& series = *details.series();
    return series.data(series.index(0), Role::UnitRole).toString();
  };
  REQUIRE(mov::test::drive_until([&] { return unit() == "ft"; }, 10s));
  CHECK(details.refreshing());
  // And once more while the newer ones are displayed.
  held.hold = true;
  bool changed = false;
  QObject::connect(&rig.fetch, &mov::app::SelectionFetch::outcome, &details,
                   [&] {
                     CHECK(details.refreshing());
                     rig.display.chooseUnits(0);
                     changed = true;
                     held.pool.release();
                   });
  REQUIRE(mov::test::drive_until(
      [&] {
        std::ignore = rig.fake.transport->complete_all(answer);
        return not details.refreshing();
      },
      30s));
  CHECK(changed);
  CHECK(unit() == "m");
}

TEST_CASE("a file's data are not refreshed", "[app][details][refresh]") {
  Rig rig{answer};
  const view::LayerId id = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("gauges.imeds"));
  rig.select(view::ProjectStationRef{.layer = id, .station = 1});
  REQUIRE(rig.settle());
  CHECK(rig.details.refreshNote() == "The data come from a file");
  int told = 0;
  QObject::connect(&rig.details, &Details::stateChanged, [&] { ++told; });
  rig.details.refresh();
  rig.time.advance(0ms);
  CHECK(told == 0);
}

TEST_CASE("a new selection never shows the previous station's data",
          "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  int header = 0;
  QObject::connect(&rig.details, &Details::headerChanged, [&] { ++header; });
  rig.selection.select(buoy());
  CHECK(header == 1);
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.series()->rowCount({}) == 0);
  CHECK(rig.details.stats()->rowCount({}) == 0);
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  CHECK(station_of(std::get<Ready>(rig.details.state()).arrival) == buoy());
}

TEST_CASE("a selection change while the series are displayed drops them",
          "[app][details]") {
  // To another station, or to none.
  const bool clear = GENERATE(false, true);
  CAPTURE(clear);
  Rig rig{answer};
  bool reselect = true;
  // Between the outcome and the display's install, before the zero-delay
  // restart: Pensacola's series must not show under the new header.
  QObject::connect(
      &rig.fetch, &mov::app::SelectionFetch::outcome,
      [&](mov::app::FetchGeneration,
          const mov::app::SelectionOutcome& outcome) {
        if (reselect and std::holds_alternative<mov::app::Fetched>(outcome)) {
          reselect = false;
          if (clear) {
            rig.selection.clear();
          } else {
            rig.selection.select(buoy());
          }
        }
      });
  // Never a Ready of another station than the selected one.
  bool mismatch = false;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    const auto* ready = std::get_if<Ready>(&rig.details.state());
    mismatch =
        mismatch or (ready != nullptr and
                     rig.selection.station() != station_of(ready->arrival));
  });
  rig.select(pensacola());
  // The pool's display finishes in this time; ManualTime does not move,
  // so the restart waits.
  CHECK_FALSE(mov::test::drive_until([&] { return mismatch; }, 1s));
  CHECK_FALSE(reselect);
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.series()->rowCount({}) == 0);
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  if (clear) {
    CHECK(rig.details.kind() == Details::Kind::Empty);
  } else {
    CHECK(station_of(std::get<Ready>(rig.details.state()).arrival) == buoy());
  }
}

TEST_CASE("progress over a USGS fetch's two steps", "[app][details]") {
  Rig rig{answer};
  rig.select(river());
  double last = 0.0;
  bool saw_two_steps = false;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    if (rig.details.progressKnown()) {
      last = rig.details.progressFraction();
      saw_two_steps = saw_two_steps or rig.details.progressText().startsWith(
                                           QStringLiteral("Step 2 of 2"));
    }
  });
  REQUIRE(rig.settle());
  CHECK(saw_two_steps);
  CHECK(last == 1.0);
  CHECK(rig.details.progressText().isEmpty());
}

TEST_CASE("the series' rows: visibility by row", "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  mov::app::SeriesListModel& series = *rig.details.series();
  int changed = 0;
  QObject::connect(&series, &mov::app::SeriesListModel::dataChanged,
                   [&] { ++changed; });
  series.setVisible(0, false);
  CHECK_FALSE(series.data(series.index(0), Role::VisibleRole).toBool());
  series.setVisible(0, false);  // unchanged: no signal
  series.setVisible(-1, true);  // no such row
  series.setVisible(3, true);
  CHECK(changed == 1);
  CHECK_FALSE(series.data(series.index(9), Role::LabelRole).isValid());
  CHECK_FALSE(series.data(series.index(0), Qt::DisplayRole).isValid());
  CHECK(series.roleNames().size() == 6);
  CHECK(series.roleNames().value(Role::PatternRole) == "linePattern");
  CHECK(rig.details.stats()->roleNames().size() == 5);
  const mov::app::StatListModel& stats = *rig.details.stats();
  CHECK(stats.data(stats.index(0), mov::app::StatListModel::LabelRole) ==
        QStringLiteral("Peak observed"));
  CHECK(stats.data(stats.index(0), mov::app::StatListModel::ColorRole)
            .value<mov::app::ChartColor>() ==
        mov::view::SeriesColor{0});  // observed
  CHECK_FALSE(stats.data(stats.index(0), Qt::DisplayRole).isValid());
  CHECK_FALSE(
      stats.data(stats.index(7), mov::app::StatListModel::LabelRole).isValid());
}

TEST_CASE("a project station's data, from its layer in memory",
          "[app][details]") {
  Rig rig{answer};
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.selection, &mov::app::Selection::forget_layer);
  const view::LayerId id = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("gauges.imeds"));
  rig.selection.select(view::ProjectStationRef{.layer = id, .station = 1});
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.loadingTitle() == QStringLiteral("Reading gauges.imeds"));
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.sent() == 0);  // nothing fetched
  CHECK(rig.details.sourceName() == QStringLiteral("gauges.imeds"));
  CHECK(rig.details.sourceToken() == QStringLiteral("project"));
  CHECK(rig.details.sourceColor().slot() == 0);
  CHECK(rig.details.stationName() == QStringLiteral("NOAA_8413320"));
  CHECK(rig.details.stationType() == QStringLiteral("IMEDS"));
  // The footer names the file, not a fetch's age.
  CHECK(rig.details.fetchAge() == QStringLiteral("From gauges.imeds"));
  CHECK(rig.details.series()->rowCount({}) == 1);
  CHECK(rig.details.seriesTitle().toStdString() ==
        "Water level");  // the file's first two lines say it

  // The layer is removed: the selection lets go, the header follows.
  int headers = 0;
  QObject::connect(&rig.details, &Details::headerChanged, &rig.details,
                   [&] { ++headers; });
  rig.projects.remove(0);
  rig.time.advance(0ms);
  CHECK(headers >= 1);
  CHECK_FALSE(rig.selection.station().has_value());
  CHECK(rig.details.kind() == Details::Kind::Empty);
}

TEST_CASE("a project station's display is each column of its table",
          "[app][details]") {
  const view::LayerId id{1};
  auto built = mov::app::build_station_content(
      id, mov::io::FileType::imeds,
      mov::test::app::imeds_table("io/imeds/msl_small.imeds"));
  REQUIRE(built);
  const mov::app::Displayed shown = mov::app::derive_display(
      {.source = mov::test::app::series_as_read(*built, 0),
       .inputs = {.units = mov::core::UnitSystem::metric,
                  .column = std::nullopt}},
      {.owner = view::ProjectStationRef{.layer = id, .station = 0},
       .requested = {},
       .zone = QTimeZone::utc(),
       .now = test_now()});
  REQUIRE(shown.series().series.size() == 1);
  CHECK(shown.text().title.toStdString() ==
        "Water level");  // the file's first two lines say it
  CHECK_FALSE(shown.text().summary.isEmpty());
  CHECK_FALSE(shown.text().tiles.empty());
}

TEST_CASE("a project station's display has the speed and direction of its wind",
          "[app][details]") {
  const view::LayerId id{1};
  auto built = mov::app::build_station_content(
      id, mov::io::FileType::station_netcdf, mov::test::app::wind_table());
  REQUIRE(built);
  const auto shown = mov::app::derive_series(
      {.source = mov::test::app::series_as_read(*built, 0),
       .inputs = {.units = mov::core::UnitSystem::metric,
                  .column = std::nullopt}});
  // The speed first, the file's own components last.
  REQUIRE(shown->series.size() == 4);
  const auto is = [&shown](std::size_t i, mov::core::Quantity q,
                           view::SeriesOrigin origin) {
    const view::ShownSeries& series = shown->series[i];
    return series.series().meta().quantity() == mov::core::QuantityId{q} and
           series.origin() == origin;
  };
  using enum mov::core::Quantity;
  constexpr mov::core::ColumnIndex u{0};
  constexpr mov::core::ColumnIndex v{1};
  CHECK(is(0, wind_speed, view::FromComponents{{u, v}}));
  CHECK(is(1, wind_direction, view::FromComponents{{u, v}}));
  CHECK(is(2, wind_u, view::FromColumn{u}));
  CHECK(is(3, wind_v, view::FromColumn{v}));
  CHECK(shown->series[0].plot().values()[0] == 5.0);
  // From the north-west: 270 + atan(4 / 3), which is 53.13 degrees.
  CHECK(std::abs(shown->series[1].plot().values()[0] - 323.1301023541560) <
        1e-9);
  // The layer holds what its file does.
  CHECK((*built)->table->schema().size() == 2);
}

TEST_CASE("a run's wind is told by its speed", "[app][details]") {
  mov::test::app::DetailsRig rig{mov::test::providers::hang};
  const view::LayerId run = mov::test::app::add_table(
      rig.projects, mov::test::app::wind_table(), QStringLiteral("fort.72"));
  rig.select(view::ProjectStationRef{.layer = run, .station = 0});
  REQUIRE(rig.settle());
  mov::app::Chart& chart = *rig.details.chart();

  CHECK(rig.details.seriesTitle() == QStringLiteral("Wind speed"));
  const QString five = QStringLiteral("5 m/s");
  CHECK(rig.stat_values() == QStringList{five, five, five});
  CHECK(chart.visibility() == std::vector{true, true, false, false});
  const QString said = chart.description();
  INFO(said.toStdString());
  CHECK(said.contains(QStringLiteral("Wind speed")));
  CHECK(
      said.contains(QStringLiteral("Hidden: Eastward wind, Northward wind.")));

  // The user's choice holds in other units.
  chart.setVisible(2, true);
  chart.setVisible(0, false);
  rig.settings.update([](view::UserSettings& s) {
    s.preferences.display.units = mov::core::UnitSystem::english;
  });
  rig.time.advance(0ms);
  REQUIRE(mov::test::drive_until(
      [&rig, &five] { return rig.stat_values().front() != five; }, 30s));
  CHECK(chart.visibility() == std::vector{false, true, true, false});
  CHECK(rig.sent() == 0);
}

TEST_CASE("a computed speed takes the stated unit and the time, and no shift",
          "[app][details]") {
  using namespace std::chrono_literals;
  // The file leaves the unit out, so nothing is computed from it as read.
  const auto built = mov::app::build_station_content(
      view::LayerId{1}, mov::io::FileType::station_netcdf,
      mov::test::app::wind_table(std::nullopt));
  REQUIRE(built);
  const auto series_of = [&](core::SeriesSettings settings) {
    return mov::app::derive_series(
               {.source =
                    mov::app::ProjectSeries{
                        .layer = *built,
                        .station = 0,
                        .settings = std::move(settings),
                        .role = mov::view::LayerRole::observations},
                .inputs = {.units = mov::core::UnitSystem::metric,
                           .column = std::nullopt}})
        ->series;
  };
  const auto schema = (*built)->table->schema();
  CHECK(series_of(core::SeriesSettings::as_read(schema)).size() == 2);

  const core::ColumnStatement knots{.unit = mov::core::SpeedUnit::knot};
  const auto series = series_of(
      core::SeriesSettings::make(
          schema, {.later = 1h,
                   .columns = {{.stated = knots,
                                .shift =
                                    core::PlainOffset{
                                        .by = 10.0,
                                        .unit = mov::core::SpeedUnit::knot}},
                               {.stated = knots}}})
          .value());
  REQUIRE(series.size() == 4);
  // The component is moved, in knots on a metric display.
  CHECK_THAT(series[2].plot().values()[0],
             Catch::Matchers::WithinRel(13.0 * 1852.0 / 3600.0));
  // 5 knots, of the file's own components.
  CHECK_THAT(series[0].plot().values()[0],
             Catch::Matchers::WithinRel(5.0 * 1852.0 / 3600.0));
  CHECK(series[0].note() == view::SeriesNote{.moved = "1 h later"});
  CHECK(series[0].series().times()[0] ==
        (*built)->table->times(mov::core::StationIndex{0})[0] + 1h);
  CHECK(series[1].series().times()[0] == series[0].series().times()[0]);
}
