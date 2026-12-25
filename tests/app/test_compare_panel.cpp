// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare panel (mov/app/compare_panel.hpp; docs/chart-design.md §7.3):
// the rows over the compare set's members, the mode, and the candidate row.

#include <QByteArray>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QtCore/QtLogging>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_test_support.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::AddRefused;
using mov::app::Candidate;
using mov::app::ComparePanel;
using mov::app::CompareSet;
using mov::test::app::buoy;
using mov::test::app::Coops;
using mov::test::app::in_layer;
using mov::test::app::layer_of;
using mov::test::app::Lines;
using mov::test::app::pensacola;
using mov::test::app::river;
using mov::test::app::slot;
using mov::view::StationRef;

/// `role` of every row of `panel`.
Lines column(const ComparePanel& panel, int role) {
  Lines out;
  for (int row = 0; row < panel.rowCount({}); ++row) {
    out.push_back(panel.data(panel.index(row), role).toString().toStdString());
  }
  return out;
}

struct Rig : mov::test::app::CompareRig {
  /// `role` of every row.
  [[nodiscard]] Lines column(int role) const { return ::column(panel, role); }
  /// The letters of the rows, "ACD".
  [[nodiscard]] std::string row_letters() const {
    std::string out;
    for (const std::string& letter : column(ComparePanel::LetterRole)) {
      out += letter;
    }
    return out;
  }

  ComparePanel panel{
      set, selection, {.catalogs = layers, .projects = projects}};
};

/// How often `signal` of `sender` came.
class Count {
 public:
  template <class Sender, class Signal>
  Count(const Sender& sender, Signal signal) {
    QObject::connect(&sender, signal, &context_, [this] { ++times_; });
  }
  [[nodiscard]] int times() const noexcept { return times_; }

 private:
  int times_ = 0;
  QObject context_;
};

/// The warnings logged while it lives. One at a time.
class Warnings {
 public:
  Warnings() : previous_{qInstallMessageHandler(&Warnings::handle)} {
    count_ = 0;
  }
  Warnings(const Warnings&) = delete;
  Warnings& operator=(const Warnings&) = delete;
  Warnings(Warnings&&) = delete;
  Warnings& operator=(Warnings&&) = delete;
  ~Warnings() { qInstallMessageHandler(previous_); }

  [[nodiscard]] static int count() noexcept { return count_; }

 private:
  static void handle(QtMsgType type, const QMessageLogContext& /*context*/,
                     const QString& /*text*/) {
    if (type == QtWarningMsg) {
      ++count_;
    }
  }
  static inline int count_ = 0;
  QtMessageHandler previous_;
};

}  // namespace

// ---- The rows ----

TEST_CASE("a row shows its member's color, letter, name and source",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.add(buoy(1));
  rig.add(pensacola());
  rig.remove('A');
  rig.add(river());

  // In slot order, whatever the order they joined in.
  CHECK(rig.panel.count() == 2);
  CHECK(rig.panel.capacity() == 6);
  CHECK(rig.column(ComparePanel::LetterRole) == Lines{"A", "B"});
  CHECK(rig.column(ComparePanel::ColorRole) == Lines{"0", "1"});
  // No catalog has the river: its id stands for its name.
  CHECK(rig.column(ComparePanel::NameRole) ==
        Lines{"USGS-01646500", "Pensacola"});
  CHECK(rig.column(ComparePanel::SourceNameRole) ==
        Lines{"USGS", "NOAA CO-OPS"});
  CHECK(rig.column(ComparePanel::ShownRole) == Lines{"true", "true"});
  CHECK_FALSE(rig.panel.data(rig.panel.index(0), Qt::DisplayRole).isValid());
  CHECK(rig.panel.rowCount(rig.panel.index(0)) == 0);
  const QList<QByteArray> roles = rig.panel.roleNames().values();
  for (const char* const role :
       {"swatch", "letter", "name", "sourceName", "shown"}) {
    CHECK(roles.contains(QByteArray{role}));
  }
}

TEST_CASE("a delegate asking of a row that went gets nothing, and no warning",
          "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  const Warnings warnings;
  CHECK_FALSE(rig.panel.data(QModelIndex{}, ComparePanel::NameRole).isValid());
  CHECK(warnings.count() == 0);
}

TEST_CASE("a panel made over a set shows its members", "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.add(buoy(3));
  rig.remove('B');
  const ComparePanel later{rig.set,
                           rig.selection,
                           {.catalogs = rig.layers, .projects = rig.projects}};
  CHECK(column(later, ComparePanel::LetterRole) == Lines{"A", "C"});
  CHECK(column(later, ComparePanel::NameRole) == Lines{"42001", "42003"});
}

TEST_CASE("the model changes inside its own begin and end",
          "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.add(buoy(3));
  Lines seen;
  const auto see = [&](std::string what) {
    return
        [&, what = std::move(what)](const QModelIndex&, int first, int last) {
          seen.push_back(std::format("{} {}-{}: {}, {}", what, first, last,
                                     rig.row_letters(), rig.panel.count()));
        };
  };
  QObject::connect(&rig.panel, &ComparePanel::rowsAboutToBeRemoved, &rig.panel,
                   see("removing"));
  QObject::connect(&rig.panel, &ComparePanel::rowsRemoved, &rig.panel,
                   see("removed"));
  QObject::connect(&rig.panel, &ComparePanel::rowsAboutToBeInserted, &rig.panel,
                   see("inserting"));
  QObject::connect(&rig.panel, &ComparePanel::rowsInserted, &rig.panel,
                   see("inserted"));
  rig.remove('B');
  rig.add(buoy(4));  // B again, between A and C
  CHECK(seen == Lines{"removing 1-1: ABC, 3", "removed 1-1: AC, 2",
                      "inserting 1-1: AC, 2", "inserted 1-1: ABC, 3"});
}

TEST_CASE("the count is told as rows come and go", "[app][compare_panel]") {
  Rig rig;
  std::vector<int> counts;
  QObject::connect(&rig.panel, &ComparePanel::countChanged, &rig.panel,
                   [&] { counts.push_back(rig.panel.count()); });
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.panel.remove(0);
  CHECK(counts == std::vector{1, 2, 1});
}

TEST_CASE("remove takes out the member of the row, not of the slot",
          "[app][compare_panel]") {
  Rig rig;
  for (const int n : {1, 2, 3, 4}) {
    rig.add(buoy(n));
  }
  rig.remove('B');
  rig.panel.remove(1);  // C
  CHECK(rig.letters() == "AD");
  CHECK(rig.row_letters() == "AD");
}

TEST_CASE("setShown hides the member of the row", "[app][compare_panel]") {
  Rig rig;
  for (const int n : {1, 2, 3}) {
    rig.add(buoy(n));
  }
  rig.remove('B');
  Lines seen;
  QObject::connect(
      &rig.panel, &ComparePanel::dataChanged, &rig.panel,
      [&](const QModelIndex& first, const QModelIndex& last,
          const QList<int>& roles) {
        CHECK(roles == QList<int>{ComparePanel::ShownRole});
        seen.push_back(std::format(
            "{}-{} {}", first.row(), last.row(),
            first.data(ComparePanel::ShownRole).toBool() ? "shown" : "hidden"));
      });
  rig.panel.setShown(1, false);  // C
  CHECK(seen == Lines{"1-1 hidden"});
  CHECK_FALSE(rig.member('C').shown);
  CHECK(rig.column(ComparePanel::ShownRole) == Lines{"true", "false"});
}

TEST_CASE("a row that is not there changes nothing", "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  const auto before = rig.set.members();
  for (const int row : {-1, 1, 6}) {
    rig.panel.remove(row);
    rig.panel.setShown(row, false);
  }
  CHECK(rig.set.members() == before);
}

TEST_CASE("a new catalog names the rows again", "[app][compare_panel]") {
  Rig rig;
  rig.add(pensacola());
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"8729840"});
  const Count changes{rig.panel, &ComparePanel::dataChanged};
  rig.install_coops();
  CHECK(changes.times() == 1);
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"Pensacola"});
}

TEST_CASE("a catalog changes no row of an empty panel",
          "[app][compare_panel]") {
  Rig rig;
  const Count changes{rig.panel, &ComparePanel::dataChanged};
  rig.install_coops();
  CHECK(changes.times() == 0);
}

TEST_CASE("a removed layer's rows go, and the others stay",
          "[app][compare_panel]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("gone.imeds");
  rig.add(in_layer(layer, 0));
  rig.add(buoy(1));
  rig.add(in_layer(layer, 1));
  CHECK(rig.column(ComparePanel::SourceNameRole) ==
        Lines{"gone.imeds", "NDBC", "gone.imeds"});
  // Between the two, the row still to go is a row, of no member.
  std::vector<QVariant> waiting;
  QObject::connect(&rig.panel, &ComparePanel::rowsRemoved, &rig.panel, [&] {
    if (rig.panel.count() == 2) {
      waiting = {rig.panel.data(rig.panel.index(1), ComparePanel::LetterRole),
                 rig.panel.data(rig.panel.index(1), ComparePanel::ShownRole)};
    }
  });
  rig.projects.remove(0);
  rig.set.forget_layer(layer);
  CHECK(waiting == std::vector{QVariant{QStringLiteral("C")}, QVariant{}});
  CHECK(rig.row_letters() == "B");
}

// ---- The mode ----

TEST_CASE("the mode changes neither the set nor the selection",
          "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  rig.selection.select(buoy(2));
  std::vector<bool> told;
  QObject::connect(&rig.panel, &ComparePanel::comparingChanged, &rig.panel,
                   [&] { told.push_back(rig.panel.comparing()); });
  CHECK_FALSE(rig.panel.comparing());
  rig.panel.setComparing(true);
  rig.panel.setComparing(true);
  rig.panel.setComparing(false);
  CHECK(told == std::vector{true, false});
  CHECK(rig.letters() == "A");
  CHECK(rig.selection.current() == buoy(2));
}

// ---- The candidate ----

TEST_CASE("the selected station is the candidate while comparing",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  CHECK_FALSE(rig.panel.candidate().has_value());
  CHECK_FALSE(rig.panel.hasCandidate());
  CHECK(rig.panel.candidateName().isEmpty());
  CHECK(rig.panel.candidateLetter().isEmpty());

  rig.panel.setComparing(true);  // with an empty set too
  CHECK(rig.panel.candidate() ==
        Candidate{.station = pensacola(), .slot = slot('A')});
  CHECK(rig.panel.hasCandidate());
  CHECK(rig.panel.candidateName() == "Pensacola");
  CHECK(rig.panel.candidateLetter() == "A");
}

TEST_CASE("the candidate is the station selected now", "[app][compare_panel]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.selection.select(buoy(1));
  rig.selection.select(buoy(2));
  CHECK(rig.panel.candidate() ==
        Candidate{.station = buoy(2), .slot = slot('A')});
  CHECK(rig.letters().empty());
  rig.selection.clear();
  CHECK_FALSE(rig.panel.candidate().has_value());
}

TEST_CASE("a member is no candidate until it leaves", "[app][compare_panel]") {
  Rig rig;
  rig.panel.setComparing(true);
  rig.add(buoy(1));
  rig.selection.select(buoy(2));
  rig.panel.addCandidate();
  CHECK(rig.set.slot_of(buoy(2)) == slot('B'));
  CHECK_FALSE(rig.panel.candidate().has_value());
  rig.panel.addCandidate();  // none
  CHECK(rig.letters() == "AB");

  rig.remove('B');
  CHECK(rig.panel.candidate() ==
        Candidate{.station = buoy(2), .slot = slot('B')});
}

TEST_CASE("a candidate at six stations has no slot, and its add is refused",
          "[app][compare_panel]") {
  Rig rig;
  rig.fill();
  rig.panel.setComparing(true);
  rig.selection.select(buoy(7));
  CHECK(rig.panel.candidate() ==
        Candidate{.station = buoy(7), .slot = std::nullopt});
  CHECK(rig.panel.hasCandidate());
  CHECK(rig.panel.candidateLetter().isEmpty());
  std::optional<std::pair<StationRef, AddRefused>> refused;
  QObject::connect(&rig.set, &CompareSet::addRefused, &rig.set,
                   [&](const StationRef& station, AddRefused why) {
                     refused.emplace(station, why);
                   });
  rig.panel.addCandidate();
  CHECK(refused == std::pair{buoy(7), AddRefused::full});

  rig.remove('D');
  CHECK(rig.panel.candidateLetter() == "D");
}

TEST_CASE("the candidate joins with the user's choice",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  rig.query.chooseDatum(0);
  rig.panel.setComparing(true);
  rig.panel.addCandidate();
  CHECK(mov::view::station_choice(rig.member('A').choice) ==
        rig.query.request().station);
}

TEST_CASE("a selected station whose layer is gone is no candidate",
          "[app][compare_panel]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("gone.imeds");
  rig.panel.setComparing(true);
  rig.selection.select(in_layer(layer));
  REQUIRE(rig.panel.hasCandidate());
  rig.projects.remove(0);  // nothing has told the selection yet
  CHECK_FALSE(rig.panel.hasCandidate());
}

TEST_CASE("the candidate is told in Compare mode only",
          "[app][compare_panel]") {
  Rig rig;
  const Count told{rig.panel, &ComparePanel::candidateChanged};
  // The changes that can make, unmake or rename a candidate.
  const auto changes = [&rig] {
    rig.selection.select(pensacola());
    rig.add(buoy(1));
    rig.remove('A');
    rig.install_coops();
    rig.selection.clear();
  };
  changes();
  CHECK(told.times() == 0);
  rig.panel.setComparing(true);
  CHECK(told.times() == 1);
  changes();
  CHECK(told.times() == 6);
  rig.panel.setComparing(false);
  CHECK(told.times() == 7);
}

// ---- AppState ----

TEST_CASE("AppState's panel hears of the selection, the catalogs, the layers",
          "[app][compare_panel]") {
  mov::test::app::AppStateRig app{mov::test::app::active_stations};
  ComparePanel& panel = *app.state->comparePanel();
  mov::app::ProjectLayerListModel& projects = *app.state->projectLayers();
  const StationRef station = in_layer(mov::test::app::add_project(
      projects, "io/imeds/msl_small.imeds", "small.imeds"));
  panel.setComparing(true);
  app.state->selection()->select(station);
  CHECK(panel.candidate() == Candidate{.station = station, .slot = slot('A')});
  panel.addCandidate();
  app.state->compare_set().add(pensacola());
  app.state->stationLayers()->install<Coops>(
      layer_of<Coops>(mov::test::app::coops_stations()));
  CHECK(std::ranges::contains(column(panel, ComparePanel::NameRole),
                              "Pensacola"));

  bool offered = false;
  QObject::connect(&panel, &ComparePanel::candidateChanged, &panel,
                   [&] { offered = offered or panel.hasCandidate(); });
  projects.remove(0);
  CHECK(column(panel, ComparePanel::NameRole) == Lines{"Pensacola"});
  CHECK_FALSE(offered);
}
