// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// "Compare all stations" of a run (mov/app/all_stations.hpp), from the plan to
// the file, over a FakeTransport. The table alone is test_all_stations_table's,
// the plan alone test_all_stations_plan's.

#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "all_stations_rig.hpp"
#include "catalog_test_support.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::AllStationsTable;
using mov::test::must;
using mov::test::app::AllStationsRig;
using mov::test::app::asks_gauge;
using mov::test::app::at_gauge;
using mov::test::app::cell;
using mov::test::app::gauge_id;
using mov::test::app::gauge_lat;
using mov::test::app::same_measures;
using mov::test::app::storm_asked_for;
using mov::test::providers::FakeResponse;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

/// The requests for water levels so far.
[[nodiscard]] std::ptrdiff_t levels_asked(const AllStationsRig& rig) {
  return mov::test::app::sent_with(rig.fake, QStringLiteral("water_level"));
}

[[nodiscard]] QString gauge(std::size_t i) {
  return QStringLiteral("Gauge %1").arg(i);
}

/// storm_asked_for, but what `other` gives for gauge `i`.
[[nodiscard]] auto all_but(std::size_t i, std::function<FakeResponse()> other) {
  return [i, other = std::move(other)](const HttpRequest& r) {
    return asks_gauge(r, i) ? other() : storm_asked_for(r);
  };
}

}  // namespace

TEST_CASE("the dialog calls the run's datum by its name",
          "[app][all_stations]") {
  AllStationsRig rig{
      {at_gauge(0)}, 1, storm_asked_for, {}, core::VerticalDatum::odn};
  rig.open();
  CHECK(rig.all.subtitle().endsWith(
      QStringLiteral(" · on Ordnance Datum (Newlyn)")));
}

TEST_CASE("opening the dialog asks nothing and says what it takes",
          "[app][all_stations]") {
  // Two stations at one gauge, one at another, and one far from any.
  AllStationsRig rig{{at_gauge(0),
                      {.name = "Beside it", .lat = gauge_lat(0) - 0.0002},
                      at_gauge(1),
                      {.name = "Far", .lat = 45.0}},
                     2};
  rig.open();
  CHECK(rig.all.title() == QStringLiteral("Coast · All stations"));
  CHECK(rig.all.subtitle() ==
        QStringLiteral("Water level · 3 of 4 stations have a gauge within "
                       "100 m · on NAVD88"));
  CHECK(rig.all.fromText() == QStringLiteral("Sep 14, 2020 00:00"));
  CHECK(rig.all.toText() == QStringLiteral("Sep 19, 2020 00:00"));
  CHECK(rig.all.table()->count() == 3);
  CHECK(rig.all.statusText().isEmpty());
  CHECK(rig.all.downloadsText() == QStringLiteral("2 downloads"));
  CHECK(rig.all.canStart());
  CHECK(not rig.all.canExport());
  CHECK(not rig.all.compared());
  CHECK(rig.all.startText() == QStringLiteral("Compare"));
  rig.time.advance(1s);
  CHECK(levels_asked(rig) == 0);

  rig.compare();
  CHECK(levels_asked(rig) == 2);
  CHECK(rig.all.statusText() == QStringLiteral("3 of 3 stations compared"));
  CHECK(rig.all.finished());
  CHECK(rig.all.compared());
  CHECK(rig.all.canExport());
}

TEST_CASE("a row has the numbers of its station's own card",
          "[app][all_stations]") {
  // Gauge 3 was down at the peak, which is at the 54th hour.
  AllStationsRig rig{
      {at_gauge(0), at_gauge(1, 3.0), at_gauge(2, -2.0), at_gauge(3)},
      4,
      [](const HttpRequest& r) {
        return asks_gauge(r, 3) ? mov::test::app::storm_with_gap(r, 48, 62)
                                : storm_asked_for(r);
      }};
  rig.open();
  const auto check_rows = [&rig] {
    const auto lines = rig.saved_file();
    REQUIRE(lines.size() == 5);
    for (std::uint32_t i = 0; i < 4; ++i) {
      const int row = rig.row_of(gauge(i));
      CAPTURE(row);
      rig.select(view::ProjectStationRef{.layer = rig.coast, .station = i});
      REQUIRE(rig.has_rows(1));
      if (rig.card.ofWindow()) {
        rig.details.chart()->zoomAt(0.5, 0.25);
        rig.time.advance(app::ComparisonCard::settle_time);
        REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
      }
      const auto shown = must(rig.card.on_screen());
      CHECK(same_measures(lines, static_cast<std::size_t>(row),
                          shown.runs.front().comparison.value()));
      const app::RunRow& card = rig.rows().front();
      CHECK(rig.text(gauge(i), AllStationsTable::MatchedRole) == card.count);
      CHECK(rig.text(gauge(i), AllStationsTable::BiasRole) == card.bias);
      CHECK(rig.text(gauge(i), AllStationsTable::RmseRole) == card.rmse);
      CHECK(rig.text(gauge(i), AllStationsTable::RSquaredRole) ==
            card.r_squared);
      CHECK(rig.text(gauge(i), AllStationsTable::PeakRole) == card.peak);
      CHECK(rig.text(gauge(i), AllStationsTable::PeakTimingRole) ==
            card.peak_timing);
      CHECK(card.peak_known == (i != 3));
    }
  };
  SECTION("over the whole time") {
    rig.compare();
    check_rows();
  }
  SECTION("over a part of it") {
    // The hours in the window that the card has: it begins just after 21:00.
    rig.all.setFromText(QStringLiteral("Sep 15, 2020 21:30"));
    rig.all.setToText(QStringLiteral("Sep 17, 2020 03:00"));
    rig.compare();
    CHECK(rig.text(gauge(0), AllStationsTable::MatchedRole) ==
          QStringLiteral("30"));
    rig.card.setOfWindow(true);
    check_rows();
  }
}

TEST_CASE("a gauge that fails is a row with its reason, and the others go on",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1), at_gauge(2)},
                     3,
                     all_but(1, mov::test::app::refusal)};
  rig.open();
  rig.compare();
  CHECK(rig.all.statusText() == QStringLiteral("2 of 3 stations compared"));
  CHECK(rig.gauges_shown().back() == gauge(1));
  // Its name is beside the reason, and not in it.
  const QString reason = rig.text(gauge(1), AllStationsTable::ReasonRole);
  CHECK(reason.startsWith(QStringLiteral("NOAA CO-OPS ")));
  CHECK(not reason.contains(gauge(1)));
  CHECK(rig.text(gauge(1), AllStationsTable::WayOutRole).isEmpty());

  // Only that one is asked again.
  const auto before = levels_asked(rig);
  CHECK(rig.all.startText() == QStringLiteral("Try 1 again"));
  CHECK(rig.all.downloadsText() == QStringLiteral("1 download"));
  rig.compare();
  CHECK(levels_asked(rig) == before + 1);
}

TEST_CASE("what was fetched is not fetched again", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2};
  rig.open();
  rig.compare();
  const auto asked = levels_asked(rig);
  CHECK(not rig.all.hasWork());  // nothing is left to compare

  rig.all.setFromText(QStringLiteral("Sep 16, 2020 00:00"));
  REQUIRE(rig.until([&rig] { return rig.all.canStart(); }));
  CHECK(rig.all.downloadsText() == QStringLiteral("Nothing to download"));
  CHECK(rig.all.statusText() ==
        QStringLiteral("2 of 2 stations compared, over another time"));
  rig.compare();
  CHECK(levels_asked(rig) == asked);
  CHECK(rig.text(gauge(0), AllStationsTable::MatchedRole) ==
        QStringLiteral("73"));

  SECTION("nor after the dialog was closed") {
    rig.all.close();
    CHECK(not rig.all.active());
    rig.open();
    CHECK(rig.all.fromText() == QStringLiteral("Sep 16, 2020 00:00"));
    CHECK(rig.all.statusText() == QStringLiteral("2 of 2 stations compared"));
    CHECK(levels_asked(rig) == asked);
  }
  SECTION("but what a shorter time left out is") {
    rig.all.close();
    const view::LayerId other = mov::test::app::add_run(
        rig.projects, mov::test::app::run_at({at_gauge(0), at_gauge(1)}),
        QStringLiteral("Other"));
    rig.all.open(other);
    REQUIRE(rig.until([&rig] { return rig.all.canStart(); }));
    // Another run of the same gauges and time.
    CHECK(rig.all.downloadsText() == QStringLiteral("Nothing to download"));
  }
}

TEST_CASE("with nothing left the gauges can be asked anew",
          "[app][all_stations]") {
  // Gauge 0 has its data by the second time.
  bool late = true;
  AllStationsRig rig{
      {at_gauge(0), at_gauge(1)}, 2, [&late](const HttpRequest& r) {
        return asks_gauge(r, 0) and late ? mov::test::app::no_data()
                                         : storm_asked_for(r);
      }};
  rig.open();
  rig.compare();
  CHECK(rig.all.statusText() == QStringLiteral("1 of 2 stations compared"));
  CHECK(rig.all.startText() == QStringLiteral("Download again"));
  CHECK(rig.all.canStart());
  const auto before = levels_asked(rig);
  late = false;
  rig.all.start();
  REQUIRE(rig.until([&rig] { return rig.all.running(); }));
  REQUIRE(rig.until([&rig] { return not rig.all.running(); }));
  CHECK(levels_asked(rig) == before + 2);
  CHECK(rig.all.statusText() == QStringLiteral("2 of 2 stations compared"));
}

TEST_CASE("a long download says how long, roughly", "[app][all_stations]") {
  constexpr std::size_t count = 400;
  AllStationsRig rig{core::to_vector(std::views::iota(std::size_t{0}, count) |
                                     std::views::transform([](std::size_t i) {
                                       return at_gauge(i);
                                     })),
                     count};
  rig.open();
  CHECK(rig.all.downloadsText() ==
        QStringLiteral("400 downloads, about 1 min"));
}

TEST_CASE("a gauge without data", "[app][all_stations]") {
  // The second gauge has the run's first station in reach too.
  const auto answers = [](const HttpRequest& r) {
    return asks_gauge(r, 0) ? mov::test::app::no_data() : storm_asked_for(r);
  };
  SECTION("leaves its station to the next one near") {
    AllStationsRig rig{{at_gauge(0)}, 2, answers};
    rig.pairs.set_tolerance(must(view::PairingTolerance::make(2'000)));
    rig.open();
    REQUIRE(rig.gauges_shown() == QStringList{gauge(0)});
    rig.compare();
    CHECK(rig.gauges_shown() == QStringList{gauge(1)});
    CHECK(rig.all.statusText() == QStringLiteral("1 of 1 stations compared"));

    // The card says the same.
    rig.select(view::ProjectStationRef{.layer = rig.coast, .station = 0});
    REQUIRE(rig.has_rows(1));
    CHECK(rig.rows().front().bias ==
          rig.text(gauge(1), AllStationsTable::BiasRole));
    // What the card found out does not empty the table.
    CHECK(rig.all.statusText() == QStringLiteral("1 of 1 stations compared"));
  }
  SECTION("and there is no other") {
    AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, answers};
    rig.open();
    rig.compare();
    CHECK(rig.text(gauge(0), AllStationsTable::ReasonRole) ==
          QStringLiteral("This gauge has no data in this time."));
  }
  SECTION("in a part of the time says nothing of the rest") {
    AllStationsRig rig{{at_gauge(0)}, 2, answers};
    rig.pairs.set_tolerance(must(view::PairingTolerance::make(2'000)));
    rig.open();
    rig.all.setFromText(QStringLiteral("Sep 16, 2020 00:00"));
    rig.compare();
    CHECK(rig.gauges_shown() == QStringList{gauge(0)});
    CHECK(rig.text(gauge(0), AllStationsTable::ReasonRole) ==
          QStringLiteral("This gauge has no data in this time."));
  }
}

TEST_CASE("the run is shifted where a gauge is not on its datum",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, storm_asked_for, 1};
  rig.open();
  rig.compare();
  CHECK(rig.text(gauge(1), AllStationsTable::ReasonRole) ==
        QStringLiteral("This gauge has no NAVD88."));
  CHECK(rig.text(gauge(1), AllStationsTable::WayOutRole) ==
        QStringLiteral("Shift the run…"));
  std::optional<app::LayerKey> wanted;
  QObject::connect(&rig.all, &app::AllStations::shiftRequested, &rig.all,
                   [&wanted](const app::LayerKey& layer) { wanted = layer; });
  rig.all.takeWayOut(rig.row_of(gauge(0)));
  CHECK(not wanted.has_value());
  rig.all.takeWayOut(rig.row_of(gauge(1)));
  CHECK(wanted == app::LayerKey{rig.coast});

  // Once it is shifted, no number of before stands.
  mov::test::app::shift(rig.projects, rig.coast, 0.5, 0h);
  REQUIRE(rig.until([&rig] { return rig.all.canStart(); }));
  CHECK(not rig.all.compared());
  CHECK(rig.all.downloadsText() == QStringLiteral("Nothing to download"));
  rig.compare();
  CHECK(rig.text(gauge(0), AllStationsTable::BiasRole) ==
        QStringLiteral("+0.500 m"));
}

TEST_CASE("a gauge of the user's own file needs no download",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), {.name = "Inland", .lat = 31.0}}, 1};
  mov::test::app::add_table(
      rig.projects,
      mov::test::app::run_at({{.name = "Logger", .lat = 31.0, .later = 1.0}}),
      QStringLiteral("My gauges"));
  rig.open();
  CHECK(rig.all.downloadsText() == QStringLiteral("1 download"));
  rig.compare();
  CHECK(rig.all.statusText() == QStringLiteral("2 of 2 stations compared"));
  rig.select(view::ProjectStationRef{.layer = rig.coast, .station = 1});
  REQUIRE(rig.has_rows(1));
  CHECK(rig.rows().front().rmse ==
        rig.text(QStringLiteral("Logger"), AllStationsTable::RmseRole));
}

TEST_CASE("the job ends cleanly", "[app][all_stations]") {
  // The first two are answered, the others never.
  AllStationsRig rig{{at_gauge(0), at_gauge(1), at_gauge(2), at_gauge(3)},
                     4,
                     [](const HttpRequest& r) {
                       FakeResponse response = storm_asked_for(r);
                       if (not asks_gauge(r, 0) and not asks_gauge(r, 1)) {
                         response.when = Hang{};
                       }
                       return response;
                     }};
  rig.open();
  rig.all.start();
  REQUIRE(rig.until_told([&rig] {
    return rig.all.statusText() == QStringLiteral("Comparing: 2 of 4 done");
  }));
  CHECK(rig.all.progress() == 0.5);
  CHECK(rig.all.downloadsText().isEmpty());
  CHECK(not rig.all.canStart());
  CHECK(not rig.all.canExport());
  // What came is in the table already.
  CHECK(not rig.text(gauge(0), AllStationsTable::RmseRole).isEmpty());
  const auto quiet = [&rig] {
    return rig.until([] { return mov::providers::Network::live_jobs() == 0; });
  };

  SECTION("by Cancel, which keeps what came") {
    rig.all.cancel();
    CHECK(not rig.all.running());
    CHECK(rig.all.statusText() == QStringLiteral("2 of 4 stations compared"));
    CHECK(not rig.all.finished());
    CHECK(rig.all.canExport());
    CHECK(rig.all.downloadsText() == QStringLiteral("2 downloads"));
    CHECK(quiet());
  }
  SECTION("as the dialog closes") {
    rig.all.close();
    CHECK(not rig.all.running());
    CHECK(quiet());
  }
  SECTION("as the layer goes, and the dialog with it") {
    rig.projects.remove(rig.projects.count() - 1);
    CHECK(not rig.all.running());
    CHECK(not rig.all.active());
    CHECK(rig.all.table()->count() == 0);
    CHECK(quiet());
  }
  SECTION("as the layer is used as observations") {
    rig.projects.setModel(rig.projects.count() - 1, false);
    REQUIRE(rig.until([&rig] { return not rig.all.active(); }));
    CHECK(quiet());
  }
  SECTION("as the run is shifted") {
    mov::test::app::shift(rig.projects, rig.coast, 1.0, 0h);
    REQUIRE(rig.until([&rig] { return rig.all.canStart(); }));
    CHECK(not rig.all.running());
    CHECK(not rig.all.compared());
    CHECK(rig.all.downloadsText() == QStringLiteral("2 downloads"));
    CHECK(quiet());
  }
  SECTION("as another session is opened") {
    rig.saved.replace({});
    CHECK(not rig.all.active());
    CHECK(quiet());
    // Whose answers are asked for anew.
    rig.open();
    CHECK(rig.all.downloadsText() == QStringLiteral("4 downloads"));
  }
  SECTION("but not for a change that gives the same pairs") {
    rig.projects.rename(rig.coast, QStringLiteral("Renamed"));
    CHECK(rig.all.title() == QStringLiteral("Renamed · All stations"));
    rig.layers.install<mov::test::app::Coops>(
        mov::test::app::layer_of<mov::test::app::Coops>(
            mov::test::app::many_gauges(4)));
    rig.wait_for_the_pool();
    CHECK(rig.all.running());
  }
}

TEST_CASE("the run goes after all were compared", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  rig.open();
  rig.compare();
  REQUIRE(rig.all.canExport());
  rig.projects.remove(rig.projects.count() - 1);
  CHECK(not rig.all.active());
  CHECK(not rig.all.compared());
  CHECK(not rig.all.canExport());
  CHECK(rig.all.proposeStatistics().isEmpty());
  CHECK(rig.all.statusText().isEmpty());
  CHECK(rig.all.downloadsText().isEmpty());
}

// An answer is in the table a quarter of a second after it came at the latest:
// between the two its run can go.
TEST_CASE("the run goes while the table has not been told all",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, [](const HttpRequest& r) {
                       FakeResponse response = storm_asked_for(r);
                       if (asks_gauge(r, 1)) {
                         response.when = Hang{};
                       }
                       return response;
                     }};
  rig.open();
  rig.all.start();
  REQUIRE(rig.until([&rig] {
    return rig.all.statusText() == QStringLiteral("Comparing: 1 of 2 done");
  }));
  REQUIRE(rig.text(gauge(0), AllStationsTable::RmseRole).isEmpty());
  const auto is_closed = [&rig] {
    return not rig.all.active() and rig.all.table()->count() == 0;
  };
  SECTION("removed") {
    rig.projects.remove(rig.projects.count() - 1);
    CHECK(is_closed());
  }
  SECTION("with its session") {
    rig.saved.replace({});
    CHECK(is_closed());
  }
}

TEST_CASE("the table is there again after a look at a station",
          "[app][all_stations]") {
  AllStationsRig rig{
      {at_gauge(0), at_gauge(1)}, 2, all_but(0, mov::test::app::no_data)};
  rig.open();
  rig.compare();
  const QStringList shown = rig.gauges_shown();
  const QString status = rig.all.statusText();
  rig.all.close();
  // Whose gauge has no data, as Details finds out too.
  rig.select(view::ProjectStationRef{.layer = rig.coast, .station = 0});
  REQUIRE(rig.until([&rig] { return not rig.pairs.inputs().without.empty(); }));
  rig.open();
  rig.wait_for_the_pool();
  CHECK(rig.gauges_shown() == shown);
  CHECK(rig.all.statusText() == status);
  CHECK(not rig.text(gauge(1), AllStationsTable::RmseRole).isEmpty());
}

TEST_CASE("other units and another zone need no new start",
          "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0, 1.0)}, 1};
  rig.open();
  rig.compare();
  const auto asked = levels_asked(rig);
  CHECK(rig.text(gauge(0), AllStationsTable::RmseRole).endsWith(u" m"));
  rig.settings.update(
      [](auto& s) { s.preferences.display.units = core::UnitSystem::english; });
  rig.set_zone("America/Chicago");
  CHECK(rig.all.compared());
  CHECK(rig.text(gauge(0), AllStationsTable::RmseRole).endsWith(u" ft"));
  rig.select(view::ProjectStationRef{.layer = rig.coast, .station = 0});
  REQUIRE(rig.has_rows(1));
  CHECK(rig.rows().front().rmse ==
        rig.text(gauge(0), AllStationsTable::RmseRole));
  CHECK(rig.rows().front().peak ==
        rig.text(gauge(0), AllStationsTable::PeakRole));
  CHECK(levels_asked(rig) >= asked);
}

TEST_CASE("a gauge that another station waits for is asked once",
          "[app][all_stations]") {
  // Gauge 0 has nothing, and hands its station to gauge 1, which was asked
  // with it.
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, [](const HttpRequest& r) {
                       if (asks_gauge(r, 0)) {
                         return mov::test::app::no_data();
                       }
                       FakeResponse response = storm_asked_for(r);
                       response.when = 400ms;
                       return response;
                     }};
  rig.pairs.set_tolerance(must(view::PairingTolerance::make(2'000)));
  rig.open();
  rig.compare();
  CHECK(rig.gauges_shown() == QStringList{gauge(1), gauge(1)});
  CHECK(levels_asked(rig) == 2);
}

// Through the commands of the menu, with the run's own file as the other
// session: its layer can have the same key.
TEST_CASE("New and Open end a comparison", "[app][all_stations]") {
  mov::test::app::AppStateRig rig{[](const HttpRequest& r) {
                                    FakeResponse response = storm_asked_for(r);
                                    if (asks_gauge(r, 1)) {
                                      response.when = Hang{};
                                    }
                                    return response;
                                  },
                                  app::no_usgs_key, mov::test::app::test_now()};
  rig.state->stationLayers()->install<mov::test::app::Coops>(
      mov::test::app::layer_of<mov::test::app::Coops>(
          mov::test::app::many_gauges(2)));
  mov::test::app::without_other_networks(*rig.state->stationLayers());
  const view::LayerId run = mov::test::app::add_run(
      *rig.state->projectLayers(),
      mov::test::app::run_at({at_gauge(0), at_gauge(1)}),
      QStringLiteral("Coast"));
  const auto until = [&rig](const std::function<bool()>& is) {
    return mov::test::drive_until(
        [&] {
          rig.time.advance(0ms);
          return is();
        },
        30s);
  };
  const mov::test::ScratchDir files;
  const auto path = files / "coast.movs";
  app::Sessions& sessions = rig.state->sessions();
  REQUIRE(sessions.save_as(path) == app::Sessions::SaveStart::started);
  REQUIRE(until([&sessions] { return not sessions.saving(); }));
  app::AllStations& all = *rig.state->allStations();
  all.open(app::LayerKey{run});
  REQUIRE(until([&all] { return all.canStart(); }));
  all.start();
  // The table has not been told yet of the one that is done.
  REQUIRE(until([&all] {
    return all.statusText() == QStringLiteral("Comparing: 1 of 2 done");
  }));
  const auto is_over = [&] {
    return not all.active() and not all.running() and not all.compared() and
           all.table()->count() == 0;
  };
  app::SessionCommands& commands = *rig.state->sessionCommands();

  SECTION("New") {
    commands.startNew();
    REQUIRE_FALSE(commands.asking());
    CHECK(is_over());
  }
  SECTION("Open") {
    commands.open(path);
    REQUIRE_FALSE(commands.asking());
    REQUIRE(until([&sessions] { return not sessions.opening(); }));
    CHECK(is_over());
    // Nothing of the session before is kept.
    const app::ProjectLayerListModel& layers = *rig.state->projectLayers();
    REQUIRE(layers.layers().size() == 1);
    all.open(app::LayerKey{layers.layers()[0].id});
    REQUIRE(until([&all] { return all.canStart(); }));
    CHECK(all.downloadsText() == QStringLiteral("2 downloads"));
    CHECK(all.table()->count() == 2);
    all.close();
  }
  // What was on its way comes to nothing.
  CHECK(until([] { return mov::providers::Network::live_jobs() == 0; }));
  rig.time.advance(app::AllStationsJob::news_interval);
  CHECK(not all.running());
  CHECK(not all.compared());
}

TEST_CASE("the time to compare", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  rig.open();
  SECTION("that is no time") {
    rig.all.setFromText(QStringLiteral("soon"));
    CHECK(rig.all.fromProblem() == QStringLiteral("Not a date and time"));
    CHECK(not rig.all.canStart());
    CHECK(rig.all.downloadsText().isEmpty());
    rig.all.setFromText(QStringLiteral("Sep 15, 2020 00:00"));
    CHECK(rig.all.fromProblem().isEmpty());
    CHECK(rig.until([&rig] { return rig.all.canStart(); }));
  }
  SECTION("outside of the run") {
    rig.all.setFromText(QStringLiteral("Sep 20, 2020 00:00"));
    CHECK(rig.all.fromProblem() ==
          QStringLiteral("The run ends Sep 19, 2020 00:00"));
    rig.all.setFromText(QStringLiteral("Sep 1, 2020 00:00"));
    CHECK(rig.all.fromProblem().isEmpty());
    rig.all.setToText(QStringLiteral("Sep 13, 2020 00:00"));
    CHECK(rig.all.toProblem() ==
          QStringLiteral("The run begins Sep 14, 2020 00:00"));
  }
  SECTION("the wrong way round") {
    rig.all.setFromText(QStringLiteral("Sep 16, 2020 00:00"));
    rig.all.setToText(QStringLiteral("Sep 15, 2020 00:00"));
    CHECK(rig.all.fromProblem() ==
          QStringLiteral("The start is not before the end"));
  }
  SECTION("by the calendar") {
    const int day = rig.all.fromDay().toInt();
    rig.all.setFromText(QStringLiteral("Sep 14, 2020 06:30"));
    rig.all.setFromDay(day + 1);
    CHECK(rig.all.fromText() == QStringLiteral("Sep 15, 2020 06:30"));
    CHECK(rig.all.toDay().toInt() == day + 5);
  }
  SECTION("in another zone") {
    rig.set_zone("America/Chicago");
    CHECK(rig.all.fromText() == QStringLiteral("Sep 13, 2020 19:00"));
    CHECK(rig.all.zone() == QStringLiteral("CDT"));
  }
}

TEST_CASE("the table is saved in its order, with the reasons",
          "[app][all_stations][export]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1, 4.0), at_gauge(2)},
                     3,
                     all_but(2, mov::test::app::no_data)};
  rig.open();
  CHECK(rig.all.proposeStatistics().isEmpty());
  rig.compare();
  CHECK(rig.gauges_shown() == QStringList{gauge(1), gauge(0), gauge(2)});
  const auto lines = rig.saved_file();
  REQUIRE(lines.size() == 4);
  CHECK(cell(lines, 0, "gauge_name") == gauge(1));
  CHECK(cell(lines, 0, "run") == QStringLiteral("Coast"));
  CHECK(cell(lines, 1, "gauge_id") == QString::fromStdString(gauge_id(0)));
  CHECK(cell(lines, 2, "rmse").isEmpty());
  CHECK(cell(lines, 2, "remark") ==
        QStringLiteral("This gauge has no data in this time."));
}

TEST_CASE("a click on a row selects its station", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1, 4.0)}, 2};
  rig.open();
  rig.compare();
  rig.all.select(0);
  CHECK(rig.selection.current() ==
        view::Selected{view::StationRef{
            view::ProjectStationRef{.layer = rig.coast, .station = 1}}});
  CHECK(rig.all.active());
  rig.all.select(7);  // no such row
  CHECK(rig.selection.station() == view::StationRef{view::ProjectStationRef{
                                       .layer = rig.coast, .station = 1}});
}

TEST_CASE("a run without a gauge near says so", "[app][all_stations]") {
  AllStationsRig rig{{{.name = "Far", .lat = 45.0}}, 1};
  rig.open();
  CHECK(rig.all.table()->count() == 0);
  CHECK(rig.all.emptyText() ==
        QStringLiteral("No station of this run has a gauge within 100 m."));
  CHECK(not rig.all.canStart());
}

TEST_CASE("only a run can be compared", "[app][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  rig.all.open(app::LayerKey{});
  CHECK(not rig.all.active());
  const view::LayerId observed = mov::test::app::add_table(
      rig.projects, mov::test::app::run_at({at_gauge(0)}),
      QStringLiteral("Observed"));
  rig.all.open(observed);
  CHECK(not rig.all.active());
}
