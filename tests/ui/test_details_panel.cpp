// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel in the harness (src/ui/qml/DetailsFrame.qml,
// DetailsPanel.qml; docs/gui-design.md §4.7, §8): the frame and the panel
// as the Shell holds them, over a real Details whose fetch is answered by
// a FakeTransport. The station's header, the loading part with Cancel, the
// data with the tiles, the series chips and the chart slot, and the
// messages with Retry.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QQmlEngine>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <ranges>
#include <utility>
#include <variant>

#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/display.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Details;
using mov::core::provider::Coops;
using mov::test::QuickHarness;
using mov::test::require_loaded;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

const mov::core::Time now =
    mov::test::providers::at(std::chrono::year{2026} / 10 / 1, 3h);

/// Pensacola, Dauphin Island, Panama City and an air gap station.
std::shared_ptr<const mov::io::CoopsCatalog> coops_catalog() {
  auto read = mov::io::parse_station_catalog(
      mov::test::catalog_text("noaa_coops", mov::test::four_coops_stations),
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* catalog = std::get_if<mov::io::CoopsCatalog>(&read->value);
  REQUIRE(catalog != nullptr);
  return std::make_shared<const mov::io::CoopsCatalog>(std::move(*catalog));
}

/// The settings: metric, in UTC.
mov::view::UserSettings in_utc() {
  mov::view::UserSettings settings;
  settings.preferences.display.zone =
      mov::view::DisplayZone{*mov::view::ZoneId::make("UTC")};
  return settings;
}

/// Pensacola selected over a FakeTransport that answers with `script`.
struct Rig {
  explicit Rig(FakeTransport::Script script)
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = now})} {
    auto layer = mov::app::build_layer<Coops>(coops_catalog());
    REQUIRE(layer.has_value());
    layers.install<Coops>(*std::move(layer));
  }

  void select(const char* gauge) {
    selection.select(mov::view::CatalogRef<Coops>{
        .id = mov::test::providers::station<Coops>(gauge)});
    time.advance(0ms);
  }
  void select_pensacola() { select("8729840"); }

  mov::test::ManualTime time;
  mov::test::FakeZones zones{{"UTC"}, "UTC"};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  // UTC, not the system zone: the tiles' times are compared as text, and
  // the system zone is the machine's (UTC in CI, US Central on a desk).
  mov::app::SettingsStore settings{in_utc()};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::SavedAnswers saved;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};
  mov::app::SelectionFetch fetch{
      {.selection = selection, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  mov::app::ModelComparison comparison{
      {.pairs = pairs, .layers = projects, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  Details details{{.selection = selection,
                   .query = query,
                   .display = display,
                   .comparison = comparison},
                  fetch,
                  {.catalogs = layers, .projects = projects},
                  time,
                  time,
                  time};
};

[[nodiscard]] mov::core::Location anywhere() {
  const auto at = mov::core::Location::make({.lat = 30.0, .lon = -87.0});
  REQUIRE(at.has_value());
  return *at;
}

/// The frame and the panel, as the Shell places them.
const QByteArray frame_and_panel = R"(
import QtQuick
import QtQuick.Layouts
import MetOceanViewer
DetailsFrame {
    id: frame
    required property DisplaySetting display
    width: 520
    height: 900
    contentFocus: panel.mainItem
    expandOffered: frame.details.hasChart
    DetailsPanel {
        id: panel
        objectName: "detailsPanel"
        Layout.fillWidth: true
        details: frame.details
        display: frame.display
        chartName: shown.chartName
    }
    StationShown {
        id: shown
        details: frame.details
    }
}
)";

/// The harness showing `rig`'s Details.
void load(QuickHarness& harness, Rig& rig) {
  static_cast<void>(require_loaded(harness.load_source(
      frame_and_panel,
      {{QStringLiteral("selection"),
        QVariant::fromValue(static_cast<QObject*>(&rig.selection))},
       {QStringLiteral("details"),
        QVariant::fromValue(static_cast<QObject*>(&rig.details))},
       {QStringLiteral("display"),
        QVariant::fromValue(static_cast<QObject*>(&rig.display))}})));
  REQUIRE(harness.show());
}

[[nodiscard]] QString text_of(const QuickHarness& harness, const char* name) {
  return mov::test::item_named(harness, name)->property("text").toString();
}

[[nodiscard]] bool shown(const QuickHarness& harness, const char* name) {
  return mov::test::item_named(harness, name)->isVisible();
}

/// The chip of series `index` in the card.
[[nodiscard]] QQuickItem& series_chip(const QuickHarness& harness, int index) {
  const QString name = QStringLiteral("seriesChip%1").arg(index);
  return *mov::test::item_in(*mov::test::item_named(harness, "detailsPanel"),
                             name.toLatin1());
}

/// The bars that a chip's swatch shows: two for a dashed line.
[[nodiscard]] int swatch_bars(const QQuickItem& item) {
  int bars = 0;
  for (const QQuickItem* const child : item.childItems()) {
    const bool bar = child->objectName() == QStringLiteral("swatchBar");
    bars += bar and child->isVisible() ? 1 : 0;
    bars += swatch_bars(*child);
  }
  return bars;
}

}  // namespace

TEST_CASE("Details shows a station's data", "[ui][details]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.details.kind() == Details::Kind::Ready; }, 30s));

  // The header.
  CHECK(text_of(harness, "cardTitle") == QStringLiteral("Pensacola"));
  CHECK(text_of(harness, "cardOverline") ==
        QStringLiteral("NOAA CO-OPS · Water level"));

  CHECK_FALSE(shown(harness, "detailsLoading"));
  CHECK_FALSE(shown(harness, "detailsMessage"));
  REQUIRE(shown(harness, "detailsStats"));
  // An observed water level: its highest, lowest and mean.
  const QQuickItem* const stats =
      mov::test::item_named(harness, "detailsStats");
  int tiles = 0;
  for (QQuickItem* const child : stats->childItems()) {
    QAccessibleInterface* const node =
        QAccessible::queryAccessibleInterface(child);
    if (node != nullptr and
        node->text(QAccessible::Name).startsWith(QStringLiteral("Highest"))) {
      const QString name = node->text(QAccessible::Name);
      INFO("name: " << name.toStdString());
      CHECK(name.startsWith(QStringLiteral("Highest, 0.3 m, Sep 28, ")));
    }
    tiles += child->property("number").isValid() ? 1 : 0;
  }
  CHECK(tiles == 3);
  CHECK(text_of(harness, "detailsSeriesTitle") ==
        QStringLiteral("Water level"));
  CHECK(text_of(harness, "detailsSummary") ==
        QStringLiteral("3 values · 6-min interval"));

  // The chart draws the panel's surface of the station's chart, and says
  // whose it is.
  QQuickItem* const chart = mov::test::item_named(harness, "detailsChart");
  CHECK(chart->property("surface").value<QObject*>() ==
        rig.details.chart()->panel());
  CHECK(rig.details.chart()->panel()->active());
  rig.time.advance(0ms);
  CHECK(chart->implicitHeight() == 162.0);
  CHECK(mov::test::item_in(*chart, "lines")->property("drawnLines").toInt() ==
        1);
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(chart);
  REQUIRE(node != nullptr);
  CHECK(node->role() == QAccessible::Chart);
  CHECK(node->text(QAccessible::Name) ==
        QStringLiteral("Water level chart, Pensacola"));
  CHECK(mov::test::accessible_description(*chart) ==
        rig.details.chart()->description());

  // The series chip hides its series.
  QQuickItem* const chip = &series_chip(harness, 0);
  CHECK(chip->property("text").toString() == QStringLiteral("Observed"));
  harness.click(*chip);
  const mov::app::SeriesListModel& series = *rig.details.series();
  CHECK_FALSE(
      series.data(series.index(0), mov::app::SeriesListModel::VisibleRole)
          .toBool());
}

TEST_CASE("The footer has the age of a run's gauge", "[ui][details]") {
  Rig rig{[](const HttpRequest& r) {
    FakeResponse response = mov::test::providers::answer(r);
    response.when = Hang{};
    return response;
  }};
  const mov::view::LayerId run = mov::test::app::add_table(
      rig.projects, mov::test::app::run_of_five_days(),
      QStringLiteral("Fine mesh"));
  rig.projects.setModel(0, true);
  QuickHarness harness;
  load(harness, rig);
  rig.selection.select(
      mov::view::ProjectStationRef{.layer = run, .station = 0});
  rig.time.advance(0ms);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.details.kind() == Details::Kind::Ready; }, 30s));

  rig.layers.set_unavailable<mov::core::provider::Usgs>();
  rig.layers.set_unavailable<mov::core::provider::Ndbc>();
  rig.time.advance(0ms);
  CHECK(text_of(harness, "detailsSummary")
            .startsWith(QStringLiteral("Fetching · ")));

  static_cast<void>(
      rig.fake.transport->complete_all(mov::test::providers::answer));
  REQUIRE(mov::test::drive_until(
      [&] {
        static_cast<void>(
            rig.fake.transport->complete_all(mov::test::providers::answer));
        return not rig.details.refreshing() and
               rig.details.chart()->content().series().size() > 1;
      },
      30s));
  CHECK(text_of(harness, "detailsFetchAge") ==
        QStringLiteral("From Fine mesh · Pensacola (NOAA CO-OPS) updated "
                       "just now"));
}

TEST_CASE("A run beside its gauge keeps the card's width", "[ui][details]") {
  const QString name =
      GENERATE(QStringLiteral("Fine mesh"),
               QStringLiteral(
                   "A fine mesh of the northern Gulf with a name that is much "
                   "longer than the card is wide"));
  CAPTURE(name.toStdString());
  bool hangs = false;
  Rig rig{[&hangs](const HttpRequest& r) {
    return hangs ? FakeResponse{.when = Hang{}}
                 : mov::test::providers::answer(r);
  }};
  const mov::view::LayerId run = mov::test::app::add_table(
      rig.projects, mov::test::app::run_of_five_days(), name);
  rig.projects.setModel(0, true);
  rig.layers.set_unavailable<mov::core::provider::Usgs>();
  rig.layers.set_unavailable<mov::core::provider::Ndbc>();
  QuickHarness harness;
  load(harness, rig);
  rig.selection.select(
      mov::view::ProjectStationRef{.layer = run, .station = 0});
  rig.time.advance(0ms);
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        return rig.details.kind() == Details::Kind::Ready and
               not rig.details.refreshing() and
               rig.details.chart()->content().series().size() > 1;
      },
      30s));
  const auto count =
      static_cast<int>(rig.details.chart()->content().series().size());
  const QQuickItem& panel = *mov::test::item_named(harness, "detailsPanel");
  const auto fits = [&panel](const QQuickItem& item) {
    const QRectF place = item.mapRectToItem(&panel, QRectF{{}, item.size()});
    return place.width() > 0.0 and place.left() >= 0.0 and
           place.right() <= panel.width() + 0.5;
  };
  CHECK(mov::test::drive_until(
      [&] {
        return std::ranges::all_of(std::views::iota(0, count),
                                   [&](int index) {
                                     return fits(series_chip(harness, index));
                                   }) and
               fits(*mov::test::item_named(harness, "detailsFetchAge")) and
               not mov::test::item_named(harness, "detailsFetchAge")
                       ->property("truncated")
                       .toBool() and
               fits(*mov::test::item_named(harness, "detailsStats")) and
               fits(*mov::test::item_named(harness, "detailsChart"));
      },
      5s));

  // The age, in two lines or more, gives way to Cancel, and nothing moves.
  const auto height = [&harness, &panel] {
    REQUIRE_FALSE(harness.window().grabWindow().isNull());
    return panel.implicitHeight();
  };
  // A frame lays it out.
  double before = 0.0;
  REQUIRE(mov::test::drive_until(
      [&] {
        before = height();
        return mov::test::item_named(harness, "detailsFetchAge")
                   ->property("lineCount")
                   .toInt() > 1;
      },
      5s));
  hangs = true;
  rig.details.refresh();
  CHECK(shown(harness, "detailsCancelRefreshButton"));
  CHECK_FALSE(shown(harness, "detailsFetchAge"));
  CHECK(height() == before);
  rig.details.cancel();
  CHECK(shown(harness, "detailsFetchAge"));
  CHECK(height() == before);
}

TEST_CASE("A tile shows the whole of a long time", "[ui][details]") {
  QuickHarness harness;
  // Narrower than the card has them.
  static_cast<void>(require_loaded(harness.load_source(R"(
import MetOceanViewer
StatTile {
    width: 126
    title: "Peak observed"
    number: "1.254 m"
    note: "Nov 2, 2008, 01:30 CDT"
}
)",
                                                       {})));
  REQUIRE(harness.show());
  const QQuickItem* const time = mov::test::item_named(harness, "statNote");
  CHECK_FALSE(time->property("truncated").toBool());
  CHECK(time->property("lineCount").toInt() == 2);
  CHECK(time->property("contentWidth").toDouble() <= time->width());
}

TEST_CASE("A chip dashes its swatch as the chart dashes the line",
          "[ui][details]") {
  Rig rig{[](const HttpRequest& r) {
    return mov::test::providers::is_coops(r)
               ? mov::test::providers::coops_answer_until(r, now)
               : mov::test::providers::answer(r);
  }};
  QuickHarness harness;
  load(harness, rig);
  // The only chip of a gauge that has just observations or just predictions.
  const auto chip_of = [&](const char* gauge) -> QQuickItem& {
    rig.select(gauge);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.details.kind() == Details::Kind::Ready; }, 30s));
    return series_chip(harness, 0);
  };
  const QQuickItem& observed = chip_of("8729840");
  REQUIRE(observed.property("text").toString() == QStringLiteral("Observed"));
  CHECK(swatch_bars(observed) == 1);
  const QQuickItem& predicted = chip_of("8729108");
  REQUIRE(predicted.property("text").toString() == QStringLiteral("Predicted"));
  CHECK(swatch_bars(predicted) == 2);
}

TEST_CASE("Without a value Details has no tiles and no room for them",
          "[ui][details]") {
  bool out = false;
  Rig rig{[&out](const HttpRequest& r) {
    return out and mov::test::providers::is_coops(r)
               ? mov::test::providers::json(R"({"metadata": {"id": "8729840"},
"data": [{"t": "2026-09-30 00:00", "v": "", "s": "", "f": "1,1,1,1", "q": "p"},
{"t": "2026-09-30 00:06", "v": "", "s": "", "f": "1,1,1,1", "q": "p"}]})")
               : mov::test::providers::answer(r);
  }};
  QuickHarness harness;
  load(harness, rig);
  const auto fetch = [&](int preset) {
    bool loading = false;
    const auto watch = QObject::connect(
        &rig.details, &Details::stateChanged, &rig.details, [&] {
          loading = loading or rig.details.kind() == Details::Kind::Loading;
        });
    rig.query.chooseRange(preset);
    rig.select_pensacola();
    REQUIRE(mov::test::drive_until(
        [&] { return loading and rig.details.kind() == Details::Kind::Ready; },
        30s));
    QObject::disconnect(watch);
  };
  fetch(0);
  REQUIRE(shown(harness, "detailsStats"));
  const double with_tiles =
      mov::test::item_named(harness, "detailsPanel")->implicitHeight();
  // The gauge was out: every row of the next answer is empty.
  out = true;
  fetch(1);
  REQUIRE(rig.details.stats()->rowCount({}) == 0);
  CHECK_FALSE(shown(harness, "detailsStats"));
  CHECK(mov::test::item_named(harness, "detailsPanel")->implicitHeight() <=
        with_tiles - 76.0);
}

TEST_CASE("Details while loading: progress and Cancel, then Retry",
          "[ui][details]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.details.kind() == Details::Kind::Loading);
  CHECK(shown(harness, "detailsLoading"));
  CHECK_FALSE(shown(harness, "detailsStats"));
  // No chart without data to draw.
  CHECK(harness.find(QStringLiteral("detailsChart")) == nullptr);
  CHECK(text_of(harness, "detailsProgressText") == QStringLiteral("Starting"));

  harness.click(*mov::test::item_named(harness, "detailsCancelButton"));
  CHECK(rig.details.kind() == Details::Kind::Cancelled);
  CHECK(shown(harness, "detailsMessage"));
  CHECK(harness.find(QStringLiteral("detailsChart")) == nullptr);
  CHECK(text_of(harness, "detailsMessageTitle") ==
        QStringLiteral("Download stopped."));
  REQUIRE(shown(harness, "detailsRetryButton"));

  harness.click(*mov::test::item_named(harness, "detailsRetryButton"));
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(shown(harness, "detailsLoading"));
}

TEST_CASE("Details of data that a session asks for and nobody has loaded",
          "[ui][details]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  QuickHarness harness;
  load(harness, rig);
  const mov::view::StationRef pensacola = mov::view::CatalogRef<Coops>{
      .id = mov::test::providers::station<Coops>("8729840")};
  // The ten years of 2010 to 2019.
  rig.query.setCustomRange(1'262'304'000'000, 1'577'836'800'000);
  rig.selection.restore(pensacola);
  rig.saved.limit({{.station = pensacola, .range = rig.query.request().range}});
  rig.time.advance(0ms);
  REQUIRE(rig.details.kind() == Details::Kind::HeldBack);
  CHECK(text_of(harness, "detailsMessageTitle") ==
        QStringLiteral("Not loaded yet."));
  REQUIRE(shown(harness, "detailsRetryButton"));
  CHECK(text_of(harness, "detailsRetryButton") == QStringLiteral("Load"));
  harness.click(*mov::test::item_named(harness, "detailsRetryButton"));
  CHECK(rig.details.kind() == Details::Kind::Loading);
}

TEST_CASE("The focus goes with the parts of Details", "[ui][details]") {
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) {
    return late ? FakeResponse{.when = Hang{}}
                : mov::test::providers::answer(r);
  }};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  const auto lands = [&] {
    return mov::test::drive_until(
        [&] { return rig.details.kind() == Details::Kind::Ready; }, 30s);
  };
  REQUIRE(lands());
  // Whether the item gets the focus once all has settled, `ringed` or not.
  const auto has_focus = [&](const char* name, bool ringed) {
    return mov::test::drive_until(
        [&] {
          const QQuickItem* const item =
              harness.find(QString::fromLatin1(name));
          return item != nullptr and item->isVisible() and
                 item->hasActiveFocus() and
                 mov::test::focus_ring_shown(*item) == ringed;
        },
        5s);
  };
  const auto fetch_again = [&] {
    rig.query.chooseRange(0);
    rig.time.advance(0ms);
    REQUIRE(rig.details.kind() == Details::Kind::Loading);
  };
  const char* const from =
      GENERATE("detailsChart", "expandButton", "seriesChip0", "unitsButton");
  const bool by_keyboard = GENERATE(true, false);
  CAPTURE(from, by_keyboard);
  // As a press on the chart does.
  auto* const quiet = harness.engine().singletonInstance<QObject*>(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("QuietFocus"));
  REQUIRE(quiet != nullptr);
  REQUIRE(QMetaObject::invokeMethod(
      quiet, "give", Q_ARG(QQuickItem*, mov::test::item_named(harness, from)),
      Q_ARG(int, by_keyboard ? Qt::TabFocusReason : Qt::MouseFocusReason)));
  REQUIRE(has_focus(from, by_keyboard));

  SECTION("a fetch, and its landing") {
    late = true;
    fetch_again();
    CHECK(has_focus("detailsCancelButton", by_keyboard));
    // Details says that it loads before the request is out.
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 30s));
    late = false;
    REQUIRE(rig.fake.transport->complete_all(mov::test::providers::answer));
    REQUIRE(lands());
    CHECK(has_focus("detailsChart", by_keyboard));
  }
  SECTION("a fetch cancelled and tried again") {
    late = true;
    fetch_again();
    REQUIRE(has_focus("detailsCancelButton", by_keyboard));
    harness.press_key(Qt::Key_Space);
    CHECK(rig.details.kind() == Details::Kind::Cancelled);
    REQUIRE(has_focus("detailsRetryButton", by_keyboard));
    late = false;
    harness.press_key(Qt::Key_Space);
    rig.time.advance(0ms);
    REQUIRE(lands());
    CHECK(has_focus("detailsChart", by_keyboard));
  }
}

TEST_CASE("Details keep their data while newer ones are fetched",
          "[ui][details][refresh]") {
  enum class Then : std::uint8_t { answers, hangs, refuses };
  Then then = Then::answers;
  Rig rig{[&then](const HttpRequest& r) {
    switch (then) {
      case Then::hangs:
        return FakeResponse{.when = Hang{}};
      case Then::refuses:
        return FakeResponse{.what = mov::test::providers::FakeAnswer{
                                .status = 400, .body = "{}"}};
      case Then::answers:
        break;
    }
    return mov::test::providers::answer(r);
  }};
  QuickHarness harness;
  load(harness, rig);
  const auto lands = [&] {
    return mov::test::drive_until(
        [&] {
          return rig.details.kind() != Details::Kind::Loading and
                 not rig.details.refreshing();
        },
        30s);
  };
  rig.select_pensacola();
  REQUIRE(lands());
  const auto* const ready = std::get_if<mov::app::Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  // What is shown, opened again as a session of its own.
  rig.saved.replace({mov::app::saved_answer(
      std::get<mov::app::FetchedArrival>(ready->arrival), {}, anywhere())});
  rig.time.advance(0ms);
  REQUIRE(lands());
  CHECK(text_of(harness, "detailsFetchAge").startsWith(u"Saved "));
  CHECK_FALSE(shown(harness, "detailsRefreshProgress"));
  CHECK_FALSE(shown(harness, "detailsCancelRefreshButton"));
  CHECK_FALSE(shown(harness, "detailsNotRefreshed"));
  const auto footer_icon = [&harness] {
    return mov::test::item_named(harness, "detailsFooterIcon")
        ->property("glyph")
        .toString();
  };
  const QString check = footer_icon();
  const auto height = [&harness] {
    REQUIRE_FALSE(harness.window().grabWindow().isNull());
    return mov::test::item_named(harness, "detailsPanel")->implicitHeight();
  };
  const double before = height();
  CHECK(mov::test::item_named(harness, "detailsFetchAge")
            ->property("lineCount")
            .toInt() == 1);  // the row has room for it
  const auto tiles_at = [&harness] {
    return mov::test::item_named(harness, "detailsStats")->mapToScene({}).y();
  };
  const double tiles_before = tiles_at();
  const mov::test::Announcements announcements;

  then = Then::hangs;
  rig.details.refresh();
  CHECK(shown(harness, "detailsChart"));
  CHECK_FALSE(shown(harness, "detailsLoading"));
  CHECK(shown(harness, "detailsRefreshProgress"));
  CHECK_FALSE(shown(harness, "detailsFetchAge"));
  CHECK(text_of(harness, "detailsSummary") ==
        QStringLiteral("Refreshing · Starting"));
  CHECK(height() == before);  // nothing moves
  CHECK(tiles_at() == tiles_before);
  // Over the tiles: a small window shows it without a scroll.
  const auto* const bar =
      mov::test::item_named(harness, "detailsRefreshProgress");
  CHECK(bar->height() > 0);
  CHECK(bar->mapToScene({0, bar->height()}).y() <= tiles_at());
  CHECK(footer_icon() != check);
  REQUIRE(
      mov::test::drive_until([&] { return rig.details.progressKnown(); }, 30s));
  CHECK(bar->property("indeterminate").toBool());  // none is done yet
  SECTION("Cancel leaves them") {
    harness.click(
        *mov::test::item_named(harness, "detailsCancelRefreshButton"));
    CHECK_FALSE(rig.details.refreshing());
    CHECK(footer_icon() == check);
    CHECK(text_of(harness, "detailsFetchAge").startsWith(u"Saved "));
    CHECK_FALSE(shown(harness, "detailsNotRefreshed"));
    CHECK(announcements.heard().empty());
  }
  SECTION("a failure is said over the tiles, and aloud") {
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 30s));
    then = Then::refuses;
    REQUIRE(rig.fake.transport->complete_all([](const HttpRequest&) {
      return FakeResponse{.what = mov::test::providers::FakeAnswer{
                              .status = 400, .body = "{}"}};
    }));
    REQUIRE(lands());
    CHECK(shown(harness, "detailsChart"));
    CHECK(shown(harness, "detailsNotRefreshed"));
    CHECK(footer_icon() != check);
    const QString why = text_of(harness, "detailsNotRefreshed");
    CHECK(why.startsWith(u"Not refreshed: "));
    CHECK(text_of(harness, "detailsFetchAge").startsWith(u"Saved "));
    CHECK_FALSE(shown(harness, "detailsRetryButton"));  // Refresh is above
    REQUIRE(announcements.heard().size() == 1);
    CHECK(announcements.heard().front().message == why);
    then = Then::answers;
    rig.details.refresh();
    CHECK_FALSE(shown(harness, "detailsNotRefreshed"));
    REQUIRE(lands());
    CHECK(text_of(harness, "detailsFetchAge").startsWith(u"Updated "));
    CHECK(footer_icon() == check);
  }
}

TEST_CASE("Details' messages: a station without a list offers no Retry",
          "[ui][details]") {
  Rig rig{mov::test::providers::answer};
  rig.layers.install<Coops>(nullptr);
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.details.kind() == Details::Kind::Unlisted);
  CHECK(text_of(harness, "detailsMessageTitle") ==
        QStringLiteral("The NOAA CO-OPS station list is still loading."));
  CHECK_FALSE(shown(harness, "detailsRetryButton"));
  // No catalog: the id names the station.
  CHECK(text_of(harness, "cardTitle") == QStringLiteral("8729840"));
  CHECK(text_of(harness, "cardOverline") == QStringLiteral("NOAA CO-OPS"));
}
