// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is said of the compare set (mov/app/compare_announcer.hpp;
// docs/chart-design.md §7.3), as AppState wires it: announced while the card
// shows the set, in a toast otherwise, and never twice.

#include <QObject>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::ComparePanel;
using mov::app::CompareSet;
using mov::app::NotificationListModel;
using mov::test::must;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::providers::any_buoy;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::HttpRequest;
using mov::test::providers::json;
using mov::view::StationRef;
using namespace std::chrono_literals;

using Lines = std::vector<std::string>;

const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

/// Buoy 42002 has no data; any other station has.
FakeResponse all_but_one(const HttpRequest& r) {
  return r.url.toString().contains(QStringLiteral("42002")) ? json("no", 403)
                                                            : any_buoy(r);
}

struct Rig : mov::test::app::AppStateRig {
  explicit Rig(FakeTransport::Script script = all_but_one)
      : AppStateRig{std::move(script), mov::app::no_usgs_key, test_now()} {
    QObject::connect(
        &panel, &ComparePanel::announced, &panel,
        [this](const QString& text) { said.push_back(text.toStdString()); });
  }

  /// "title | body [action]" of every toast shown.
  [[nodiscard]] Lines toasts() const {
    const NotificationListModel& model = *state->notifications();
    Lines out;
    for (int row = 0; row < model.rowCount({}); ++row) {
      const auto cell = [&](int role) {
        return model.data(model.index(row), role);
      };
      std::string line =
          cell(NotificationListModel::TitleRole).toString().toStdString();
      if (const QString body = cell(NotificationListModel::BodyRole).toString();
          not body.isEmpty()) {
        line += " | " + body.toStdString();
      }
      for (const QString& action :
           cell(NotificationListModel::ActionsRole).toStringList()) {
        line += " [" + action.toStdString() + "]";
      }
      out.push_back(line);
    }
    return out;
  }
  /// Runs the loop until no member is on its way.
  [[nodiscard]] bool land() {
    time.advance(0ms);
    return mov::test::drive_until(
        [this] {
          return std::ranges::none_of(set.members(), [this](const auto& m) {
            return m and state->compare().data().takes_cancel(m->id);
          });
        },
        30s);
  }
  void fill() {
    for (const int n : {1, 3, 4, 5, 6, 7}) {
      set.add(buoy(n));
    }
  }

  CompareSet& set = state->compare().set();
  ComparePanel& panel = *state->comparePanel();
  Lines said;
};

}  // namespace

TEST_CASE("a station added away from the card is told in a toast",
          "[app][compare_announcer]") {
  Rig rig;
  rig.set.add(buoy(1));
  CHECK(rig.toasts() == Lines{"42001 added to compare as A [Compare]"});
  rig.set.add(buoy(3));  // one toast at a time
  CHECK(rig.toasts() == Lines{"42003 added to compare as B [Compare]"});
  REQUIRE(rig.land());
  CHECK(rig.said.empty());
  CHECK(rig.toasts().size() == 1);

  rig.state->notifications()->act(0, 0);
  CHECK(rig.panel.comparing());
  CHECK(rig.toasts().empty());
}

TEST_CASE("the card tells of a station that joins, and of its data",
          "[app][compare_announcer]") {
  Rig rig;
  rig.set.add(buoy(1));
  rig.panel.setComparing(true);
  CHECK(rig.toasts().empty());  // what it offered is done
  rig.set.add(buoy(2));
  CHECK(rig.said == Lines{"42002 added to compare as B"});
  rig.said.clear();
  REQUIRE(rig.land());
  // Each failure by itself, and one message for all when the last is there.
  CHECK(rig.said == Lines{"42002: NDBC turned the request down.",
                          "1 of 2 stations loaded"});
  CHECK(rig.toasts().empty());

  // The series held, displayed again: no news.
  rig.said.clear();
  rig.state->displaySetting()->chooseUnits(1);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state->compare().data().displays_running() == 0; },
      30s));
  CHECK(rig.said.empty());
}

TEST_CASE("a Cancel is the user's own, and is not told",
          "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.set.add(buoy(1));
  rig.time.advance(0ms);
  rig.said.clear();
  rig.panel.cancel(0);
  CHECK(rig.said.empty());
  // A Retry's end is.
  rig.panel.retry(0);
  REQUIRE(rig.land());
  CHECK(rig.said == Lines{"1 of 1 station loaded"});
}

TEST_CASE("a whole set's data are one message, when the last has settled",
          "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.fill();
  rig.said.clear();
  REQUIRE(rig.land());
  CHECK(rig.said == Lines{"6 of 6 stations loaded"});

  SECTION("a new range, and one of them cancelled") {
    rig.said.clear();
    rig.panel.range()->chooseRange(0);
    rig.time.advance(mov::app::CompareData::range_settle);
    rig.panel.cancel(0);
    REQUIRE(rig.land());
    CHECK(rig.said == Lines{"5 of 6 stations loaded"});
  }
  SECTION("a new range, and one of them taken out") {
    rig.said.clear();
    rig.panel.range()->chooseRange(0);
    rig.time.advance(mov::app::CompareData::range_settle);
    rig.set.toggle(buoy(1));
    REQUIRE(rig.land());
    CHECK(rig.said ==
          Lines{"42001 removed from compare", "5 of 5 stations loaded"});
  }
}

TEST_CASE("a refresh is told of when it is over", "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.set.add(buoy(1));
  rig.set.add(buoy(3));
  REQUIRE(rig.land());
  rig.said.clear();
  rig.panel.refresh();
  rig.time.advance(0ms);
  CHECK(rig.said.empty());
  SECTION("all of it") {
    REQUIRE(rig.land());
    CHECK(rig.said == Lines{"2 of 2 stations loaded"});
  }
  SECTION("given up for one, which the user knows") {
    rig.panel.cancel(0);
    CHECK(rig.said.empty());
    REQUIRE(rig.land());
    CHECK(rig.said == Lines{"1 of 2 stations not refreshed"});
  }
  SECTION("in vain for both, which stall") {
    rig.time.advance(mov::app::StationFetch::stall_timeout);
    REQUIRE(rig.land());
    REQUIRE(rig.said.size() == 2);  // and nothing of "2 of 2 loaded"
    CHECK(rig.said.front().starts_with("42001: Not refreshed: "));
    CHECK(rig.said.back().starts_with("42003: Not refreshed: "));
  }
}

TEST_CASE("a refresh that one station did not get says so of it",
          "[app][compare_announcer]") {
  bool broken = false;
  Rig rig{[&broken](const HttpRequest& r) {
    const bool first = r.url.toString().contains(QStringLiteral("42001"));
    return broken and first ? json("no", 403) : any_buoy(r);
  }};
  rig.panel.setComparing(true);
  rig.set.add(buoy(1));
  rig.set.add(buoy(3));
  REQUIRE(rig.land());
  rig.said.clear();
  broken = true;
  rig.panel.refresh();
  REQUIRE(rig.land());
  REQUIRE(rig.said.size() == 2);
  CHECK(rig.said.front().starts_with("42001: Not refreshed: "));
  CHECK(rig.said.back() == "1 of 2 stations not refreshed");
}

TEST_CASE("the last station on its way can be taken out",
          "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.set.add(buoy(1));
  rig.time.advance(0ms);
  rig.set.add(buoy(3));  // it waits for the time to go on
  const auto has_landed = [&] {
    return not mov::app::can_cancel(
        *rig.state->compare().data().state(must(rig.set.members().front()).id));
  };
  REQUIRE(mov::test::drive_until(has_landed, 30s));
  rig.said.clear();

  SECTION("the others have loaded then") {
    rig.set.toggle(buoy(3));
    CHECK(rig.said ==
          Lines{"42003 removed from compare", "1 of 1 station loaded"});
  }
  SECTION("not when they had before the card was opened again") {
    rig.panel.setComparing(false);
    rig.panel.setComparing(true);
    rig.set.toggle(buoy(3));
    CHECK(rig.said == Lines{"42003 removed from compare"});
  }
}

TEST_CASE("a station that the user takes out is told",
          "[app][compare_announcer]") {
  Rig rig;
  rig.set.add(buoy(1));
  rig.set.add(buoy(3));
  rig.set.toggle(buoy(3));
  CHECK(rig.toasts() == Lines{"42003 removed from compare [Compare]"});
  rig.panel.setComparing(true);
  rig.said.clear();
  rig.panel.remove(0);
  CHECK(rig.said == Lines{"42001 removed from compare"});
  CHECK(rig.toasts().empty());
}

TEST_CASE("clearing and its Undo are one message each",
          "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.set.add(buoy(1));
  rig.set.add(buoy(3));
  rig.time.advance(0ms);
  rig.set.add(buoy(4));  // it waits for the time to go on
  const auto first_landed = [&] {
    return not mov::app::can_cancel(
        *rig.state->compare().data().state(must(rig.set.members().front()).id));
  };
  REQUIRE(mov::test::drive_until(first_landed, 30s));
  rig.said.clear();
  // Not that they have loaded: they are gone.
  rig.panel.clear();
  CHECK(rig.said == Lines{"3 stations removed from compare"});
  rig.panel.undoClear();
  CHECK(rig.said ==
        Lines{"3 stations removed from compare", "3 stations back in compare"});
  rig.said.clear();
  rig.time.advance(mov::app::CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK(rig.said == Lines{"3 of 3 stations loaded"});
  CHECK(rig.toasts().empty());

  // One station by itself is told by its name still.
  rig.said.clear();
  rig.set.add(buoy(5));
  CHECK(rig.said == Lines{"42005 added to compare as D"});
}

TEST_CASE("a selected station that a full set has no room for is told once",
          "[app][compare_announcer]") {
  Rig rig;
  rig.fill();
  rig.panel.setComparing(true);
  rig.said.clear();
  rig.state->selection()->select(buoy(8));
  const std::string full =
      "42008. Compare holds 6 stations. Remove one to add this one.";
  CHECK(rig.said == Lines{full});
  rig.state->selection()->select(buoy(1));  // a member
  CHECK(rig.said.size() == 1);
  rig.state->selection()->select(buoy(8));
  CHECK(rig.said == Lines{full, full});
}

TEST_CASE("a station refused is a toast, in the card too",
          "[app][compare_announcer]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.fill();
  rig.said.clear();
  rig.set.add(buoy(8));
  CHECK(rig.toasts() ==
        Lines{"Compare holds 6 stations | Remove one to add 42008."});
  rig.panel.setComparing(false);
  rig.set.add(buoy(3));
  CHECK(rig.toasts() == Lines{"42003 is in compare already, as B [Compare]"});
  CHECK(rig.said.empty());
}

TEST_CASE("a removed layer's stations are one message, which names the layer",
          "[app][compare_announcer]") {
  Rig rig;
  mov::app::ProjectLayerListModel& projects = *rig.state->projectLayers();
  const mov::view::LayerId layer = mov::test::app::add_project(
      projects, "io/imeds/msl_small.imeds", QStringLiteral("run.imeds"));
  for (const std::uint32_t station : {0U, 1U}) {
    rig.set.add(
        mov::view::ProjectStationRef{.layer = layer, .station = station});
  }
  rig.set.add(buoy(1));
  rig.panel.setComparing(true);
  rig.said.clear();
  projects.remove(0);
  CHECK(rig.toasts() ==
        Lines{"run.imeds removed: 2 of its stations left compare"});
  CHECK(rig.said.empty());
}
