// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare panel (mov/app/compare_panel.hpp; docs/chart-design.md §7.3):
// the rows over the compare set's members and what each says, the mode, the
// candidate row, the measure, the highlight, and opening a member's Details.
// The words by themselves are test_compare_words.cpp's.

#include <QByteArray>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtCore/QtLogging>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/details.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::AddRefused;
using mov::app::Candidate;
using mov::app::CompareData;
using mov::app::ComparePanel;
using mov::app::CompareSet;
using mov::app::MemberId;
using mov::test::must;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::test_now;
using mov::test::providers::any_buoy;
using mov::test::providers::FakeTransport;
using mov::test::providers::HttpRequest;
using mov::test::providers::json;
using mov::view::StationRef;
using RowAction = ComparePanel::RowAction;
using RowKind = ComparePanel::RowKind;
using namespace std::chrono_literals;

/// Texts as std::string, which a failed CHECK prints.
using Lines = std::vector<std::string>;

/// Buoys no catalog lists: a member needs none.
const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

[[nodiscard]] mov::view::CompareSlot slot(char letter) {
  return must(
      mov::view::CompareSlot::make(static_cast<std::size_t>(letter - 'A')));
}

/// The first station of project layer `layer`, or the one at `station`.
[[nodiscard]] StationRef in_layer(mov::view::LayerId layer,
                                  std::uint32_t station = 0) {
  return mov::view::ProjectStationRef{.layer = layer, .station = station};
}

/// `role` of every row of `panel`.
Lines column(const ComparePanel& panel, int role) {
  Lines out;
  for (int row = 0; row < panel.rowCount({}); ++row) {
    out.push_back(panel.data(panel.index(row), role).toString().toStdString());
  }
  return out;
}

/// The letters of the rows, "ACD".
std::string letters_of(const ComparePanel& panel) {
  std::string out;
  for (int row = 0; row < panel.rowCount({}); ++row) {
    out += panel.data(panel.index(row), ComparePanel::ColorRole)
               .value<mov::app::ChartColor>()
               .letter()
               .toStdString();
  }
  return out;
}

/// The panel over a compare set with its fetches and its chart. No CO-OPS
/// catalog is there at first.
struct Rig : mov::test::app::CompareDataRig {
  explicit Rig(FakeTransport::Script script = any_buoy)
      : CompareDataRig{std::move(script), mov::fetch::RetryPolicy::defaults(),
                       false} {}

  /// The member in slot `letter`, which must be taken.
  [[nodiscard]] mov::app::Member member(char letter) const {
    return must(set.members()[slot(letter).index()]);
  }
  void remove(char letter) { set.remove(member(letter).id); }
  /// Six buoys, A to F.
  void fill() {
    for (const int n : {1, 2, 3, 4, 5, 6}) {
      add(buoy(n));
    }
  }
  /// The letters of the slots taken, "ACD".
  [[nodiscard]] std::string letters() const {
    std::string out;
    for (const char letter : {'A', 'B', 'C', 'D', 'E', 'F'}) {
      if (set.members()[slot(letter).index()]) {
        out += letter;
      }
    }
    return out;
  }
  void install_coops() {
    layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  }
  mov::view::LayerId add_layer(QString name) {
    return mov::test::app::add_project(projects, "io/imeds/msl_small.imeds",
                                       std::move(name));
  }

  /// `role` of every row, or of the one at `row`.
  [[nodiscard]] Lines column(int role) const { return ::column(panel, role); }
  [[nodiscard]] QVariant cell(int row, int role) const {
    return panel.data(panel.index(row), role);
  }
  [[nodiscard]] std::string text(int row, int role) const {
    return cell(row, role).toString().toStdString();
  }
  [[nodiscard]] RowKind kind(int row) const {
    return cell(row, ComparePanel::KindRole).value<RowKind>();
  }
  [[nodiscard]] mov::app::Severity::Level severity(int row) const {
    return cell(row, ComparePanel::SeverityRole)
        .value<mov::app::Severity::Level>();
  }
  [[nodiscard]] RowAction action(int row) const {
    return cell(row, ComparePanel::ActionRole).value<RowAction>();
  }
  /// The letters of the rows, "ACD".
  [[nodiscard]] std::string row_letters() const { return letters_of(panel); }

  mov::app::CompareChartFeed feed{{.set = set,
                                   .data = *compare,
                                   .display = display,
                                   .stations = {.catalogs = layers,
                                                .projects = projects,
                                                .answers = &saved},
                                   .pairs = pairs},
                                  time,
                                  time};
  mov::app::CompareUndo undo{
      set,
      *compare,
      {.catalogs = layers, .projects = projects, .answers = &saved}};
  mov::app::ComparePanelServices services{
      .set = set,
      .data = *compare,
      .undo = undo,
      .feed = feed,
      .selection = selection,
      .query = query,
      .display = display,
      .stations = {.catalogs = layers, .projects = projects, .answers = &saved},
      .clock = time};
  ComparePanel panel{services};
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
  CHECK(rig.row_letters() == "AB");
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
       {"seriesColor", "name", "sourceName", "shown"}) {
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
  const ComparePanel later{rig.services};
  CHECK(letters_of(later) == "AC");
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

TEST_CASE("clearing leaves no row, and says what Undo brings back",
          "[app][compare_panel]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("run.imeds");
  rig.add(in_layer(layer));
  rig.add(buoy(1));
  rig.add(buoy(2));
  const Count told{rig.panel, &ComparePanel::undoChanged};
  CHECK_FALSE(rig.panel.canUndoClear());
  CHECK(rig.panel.clearedText().isEmpty());
  CHECK(rig.panel.undoName().isEmpty());

  rig.panel.setComparing(true);
  rig.panel.clear();
  CHECK(rig.panel.count() == 0);
  CHECK(rig.panel.title() == "Compare stations");
  CHECK(told.times() == 1);
  CHECK(rig.panel.canUndoClear());
  CHECK(rig.panel.clearedText() == "3 stations removed from compare");
  CHECK(rig.panel.undoName() == "Undo, bring back 3 stations");
  // The card can be closed meanwhile.
  rig.panel.close();
  rig.panel.setComparing(true);
  // What was removed is what it was; what comes back is less.
  rig.projects.remove(0);
  CHECK(told.times() == 2);
  CHECK(rig.panel.clearedText() == "3 stations removed from compare");
  CHECK(rig.panel.undoName() == "Undo, bring back 2 stations");

  rig.panel.undoClear();
  CHECK(rig.row_letters() == "BC");
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"42001", "42002"});
  CHECK_FALSE(rig.panel.canUndoClear());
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
        CHECK(roles.contains(ComparePanel::ShownRole));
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
  const MemberId id = rig.landed(buoy(1));
  rig.add(in_layer(rig.add_layer(QStringLiteral("run"))));
  rig.panel.setComparing(true);
  const auto before = rig.set.members();
  const auto range = mov::app::asked_of(rig.range());
  const std::size_t sent = rig.sent();
  for (const int row : {-1, 2, 6}) {
    rig.panel.remove(row);
    rig.panel.setShown(row, false);
    rig.panel.retry(row);
    rig.panel.cancel(row);
    rig.panel.showRange(row);
    rig.panel.toggleHighlight(row);
    rig.panel.openDetails(row);
  }
  rig.turn();
  CHECK(rig.set.members() == before);
  CHECK(rig.set.highlighted() == std::nullopt);
  CHECK_FALSE(rig.selection.active());
  CHECK(rig.panel.comparing());
  CHECK(mov::app::asked_of(rig.range()) == range);
  CHECK(std::holds_alternative<mov::app::Ready>(rig.state(id)));
  CHECK(rig.sent() == sent);
}

TEST_CASE("a new catalog names the rows again", "[app][compare_panel]") {
  Rig rig;
  rig.add(pensacola());
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"8729840"});
  const Count changes{rig.panel, &ComparePanel::dataChanged};
  rig.install_coops();
  CHECK(changes.times() > 0);
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"Pensacola"});
}

TEST_CASE("an opened session names the rows, and says how old its data are",
          "[app][compare_panel][saved_answers]") {
  const auto level = mov::test::app::answered(mov::test::app::saved_pensacola(
      mov::core::coops::ObservedVsPredicted{}, mov::core::coops::Datum::msl));
  Rig rig{mov::test::providers::hang};
  rig.add(pensacola());
  REQUIRE(rig.column(ComparePanel::NameRole) == Lines{"8729840"});
  CHECK(rig.panel.savedText().isEmpty());
  rig.remove('A');
  rig.time.advance(std::chrono::hours{5});
  const Count words{rig.panel, &ComparePanel::wordsChanged};
  rig.saved.replace({level});
  CHECK(words.times() > 0);
  rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  // No catalog has it.
  CHECK(rig.column(ComparePanel::NameRole) == Lines{"As it was saved"});
  CHECK(rig.panel.savedText().startsWith("Saved Oct 1"));
  CHECK(rig.column(ComparePanel::NoteRole) == Lines{""});
  // Asked for newer ones in vain: nobody lists it.
  CHECK(rig.panel.refreshNote().isEmpty());
  rig.panel.refresh();
  CHECK(rig.panel.savedText().startsWith("Saved Oct 1"));
  CHECK(rig.panel.loadedText() == "Refreshing 1 station");
  CHECK_FALSE(rig.panel.allLoaded());
  CHECK(rig.panel.refreshNote() == "Data are on their way");
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.panel.savedText().startsWith("Saved Oct 1"));
  CHECK(rig.column(ComparePanel::NoteRole)
            .front()
            .starts_with("Not refreshed: "));
  CHECK(rig.column(ComparePanel::SentenceRole)
            .front()
            .contains("Not refreshed: "));
}

TEST_CASE("a station's lost choice is noted in its row",
          "[app][compare_panel][saved_answers]") {
  Rig rig;
  rig.install_coops();
  // Pensacola serves no IGLD85.
  mov::app::KeptMembers kept;
  kept.front() = mov::app::KeptMember{
      .choice = mov::view::from_saved(mov::test::app::saved_pensacola(
          mov::core::coops::ObservedVsPredicted{},
          mov::core::coops::Datum::igld85)),
      .shown = true};
  rig.set.put_back(kept);
  CHECK(rig.column(ComparePanel::NoteRole)
            .front()
            .starts_with("No longer offers IGLD85"));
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
      waiting = {rig.panel.data(rig.panel.index(1), ComparePanel::ColorRole),
                 rig.panel.data(rig.panel.index(1), ComparePanel::ShownRole)};
    }
  });
  rig.projects.remove(0);
  rig.set.forget_layer(layer);
  CHECK(waiting ==
        std::vector{QVariant::fromValue(mov::app::ChartColor{slot('C')}),
                    QVariant{}});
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
  CHECK(rig.selection.station() == buoy(2));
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

// ---- What a row says ----

TEST_CASE("a row says its line's datum, interval and peak",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  const MemberId gauge = rig.landed(pensacola());
  rig.landed(buoy(1));
  CHECK(rig.kind(0) == RowKind::Drawn);
  CHECK(rig.text(0, ComparePanel::DetailRole) == "NOAA CO-OPS · MSL · 6-min");
  CHECK(rig.text(0, ComparePanel::StateTextRole).empty());
  // As Details' tiles have them: peak observed, and largest residual.
  const auto tiles = rig.ready(gauge).shown->text().tiles;
  CHECK(rig.cell(0, ComparePanel::PeakRole) == tiles[0].value);
  CHECK(rig.text(0, ComparePanel::PeakTimeRole) ==
        "peak " + tiles[0].when.toStdString());
  CHECK(rig.text(0, ComparePanel::SentenceRole) ==
        std::format("A, Pensacola, NOAA CO-OPS, MSL, 6-min, peak {} at {}, "
                    "shown",
                    tiles[0].value.toStdString(), tiles[0].when.toStdString()));

  rig.panel.setMeasureIndex(2);
  CHECK(rig.cell(0, ComparePanel::PeakRole) == tiles[2].value);
  CHECK(rig.text(0, ComparePanel::PeakTimeRole) ==
        "largest " + tiles[2].when.toStdString());
  CHECK(rig.kind(1) == RowKind::NoLine);
  CHECK(rig.text(1, ComparePanel::DetailRole) ==
        "NDBC · Sits out: no predictions");
  CHECK(rig.text(1, ComparePanel::StateTextRole) == "Sits out: no predictions");
  CHECK(rig.text(1, ComparePanel::PeakRole).empty());
}

TEST_CASE("the peak's time is in the display zone", "[app][compare_panel]") {
  Rig rig;
  rig.landed(buoy(1));
  const std::string before = rig.text(0, ComparePanel::PeakTimeRole);
  bool told = false;
  QObject::connect(&rig.panel, &ComparePanel::dataChanged, &rig.panel,
                   [&](const auto&, const auto&, const QList<int>& roles) {
                     told = told or
                            roles == QList<int>{ComparePanel::PeakTimeRole,
                                                ComparePanel::NoteRole,
                                                ComparePanel::SentenceRole};
                   });
  rig.set_zone("America/Chicago");
  CHECK(told);
  CHECK(rig.text(0, ComparePanel::PeakTimeRole) != before);
}

TEST_CASE("Show brings the days of a file, and the peak is of the range",
          "[app][compare_panel]") {
  Rig rig;
  rig.landed(in_layer(rig.add_layer(QStringLiteral("run"))));
  const std::string whole = rig.text(0, ComparePanel::PeakRole);
  CHECK_FALSE(whole.empty());
  CHECK(rig.action(0) == RowAction::NoAction);

  // Beside a buoy the range is the set's, years after the file.
  rig.landed(buoy(1));
  CHECK(rig.action(0) == RowAction::ShowRange);
  CHECK(rig.text(0, ComparePanel::PeakRole).empty());

  rig.panel.showRange(0);
  rig.time.advance(CompareData::range_settle);
  CHECK(rig.action(0) == RowAction::NoAction);
  CHECK(rig.text(0, ComparePanel::PeakRole) == whole);
  // Without the first value, which is the highest, another is.
  const auto start = rig.panel.range()->rangeStartMs().toLongLong();
  const auto end = rig.panel.range()->rangeEndMs().toLongLong();
  REQUIRE(rig.panel.range()->setCustomRange(start + 60'000, end) ==
          mov::app::RangeField::RangeOutcome::Accepted);
  rig.time.advance(CompareData::range_settle);
  CHECK_FALSE(rig.text(0, ComparePanel::PeakRole).empty());
  CHECK(rig.text(0, ComparePanel::PeakRole) != whole);
}

TEST_CASE("the range of files' stations is the time that their chart spans",
          "[app][compare_panel]") {
  Rig rig;
  rig.set_zone("UTC");
  rig.landed(in_layer(rig.add_layer(QStringLiteral("run"))));
  const mov::app::RangeField& range = *rig.panel.range();
  CHECK(range.rangeText() == "Jul 1, 2015");
  CHECK_FALSE(range.rangeNote().isEmpty());
  // One made over the set has it too.
  ComparePanel later{rig.services};
  CHECK(later.range()->rangeText() == "Jul 1, 2015");
  rig.landed(buoy(1));
  CHECK(range.rangeText() == rig.query.rangeText());
}

TEST_CASE("Show asks for the last year of a file, not for all of it",
          "[app][compare_panel]") {
  Rig rig;
  rig.landed(mov::test::app::project_station(rig, "io/imeds/msl_years.imeds"));
  rig.landed(buoy(1));
  REQUIRE(rig.action(0) == RowAction::ShowRange);
  rig.panel.showRange(0);
  rig.time.advance(CompareData::range_settle);
  using namespace std::chrono;
  const auto asked = must(rig.compare->covered());
  CHECK(asked.end() - asked.begin() == days{365});
  CHECK(asked.contains(mov::core::Time{sys_days{2015y / 7 / 1}}));
  CHECK(rig.kind(0) == RowKind::Drawn);
  // Not the 2.5 of 2012.
  CHECK(rig.text(0, ComparePanel::PeakRole).starts_with("0.9"));
}

TEST_CASE("a row that loads says how far, and can be cancelled and asked again",
          "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  CHECK(rig.kind(0) == RowKind::Loading);
  CHECK(rig.text(0, ComparePanel::StateTextRole) == "Starting");
  CHECK(rig.action(0) == RowAction::Cancel);
  rig.turn();
  rig.panel.cancel(0);
  CHECK(rig.kind(0) == RowKind::Problem);
  CHECK(rig.text(0, ComparePanel::StateTextRole) == "Cancelled");
  CHECK(rig.action(0) == RowAction::Retry);
  CHECK(rig.severity(0) == mov::app::Severity::Level::Info);

  Lines told;
  QObject::connect(&rig.panel, &ComparePanel::dataChanged, &rig.panel, [&] {
    if (told.empty() or
        told.back() != rig.text(0, ComparePanel::StateTextRole)) {
      told.push_back(rig.text(0, ComparePanel::StateTextRole));
    }
  });
  rig.panel.retry(0);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.kind(0) == RowKind::Drawn);
  CHECK(told.back().empty());
  CHECK(told.size() > 1);
}

TEST_CASE("a row that was refreshed in vain can be asked again",
          "[app][compare_panel][saved_answers]") {
  const auto level =
      mov::test::app::answered(mov::test::app::saved_pensacola());
  Rig rig{[](const HttpRequest&) { return json("no", 403); }};
  rig.saved.replace({level});
  rig.landed(pensacola());
  CHECK(rig.kind(0) == RowKind::Drawn);
  CHECK(rig.action(0) == RowAction::NoAction);
  rig.time.advance(std::chrono::hours{5});
  rig.compare->refresh();
  CHECK(rig.kind(0) == RowKind::Drawn);
  CHECK(rig.action(0) == RowAction::Cancel);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.action(0) == RowAction::Retry);
  CHECK(rig.panel.loadedText() == "1 of 1 station not refreshed");
  CHECK_FALSE(rig.panel.allLoaded());
  rig.panel.retry(0);
  CHECK(rig.panel.loadedText() == "Refreshing 1 station");
  CHECK(rig.kind(0) == RowKind::Drawn);
  CHECK(rig.action(0) == RowAction::Cancel);
}

TEST_CASE("the footer counts the stations that were not refreshed",
          "[app][compare_panel]") {
  bool broken = false;
  Rig rig{[&broken](const HttpRequest& r) {
    const bool first = r.url.toString().contains(QStringLiteral("42001"));
    return broken and first ? json("no", 403) : any_buoy(r);
  }};
  rig.landed(buoy(1));
  rig.landed(buoy(2));
  rig.landed(buoy(3));
  CHECK(rig.panel.allLoaded());
  broken = true;
  rig.compare->refresh();
  CHECK(rig.panel.loadedText() == "Refreshing 3 stations");
  rig.turn();
  SECTION("one got nothing") {
    REQUIRE(rig.land());
    CHECK(rig.panel.loadedText() == "1 of 3 stations not refreshed");
  }
  SECTION("and another was cancelled") {
    rig.panel.cancel(1);
    REQUIRE(rig.land());
    CHECK(rig.panel.loadedText() == "2 of 3 stations not refreshed");
  }
  CHECK_FALSE(rig.panel.allLoaded());
  broken = false;
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.panel.loadedText() == "3 of 3 stations loaded");
  CHECK(rig.panel.allLoaded());
}

TEST_CASE("Refresh says why it is off", "[app][compare_panel]") {
  Rig rig;
  CHECK(rig.panel.refreshNote() == "Add a station to compare first");
  rig.add(mov::test::app::project_station(rig));
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.panel.refreshNote() == "The data come from a file");
  const Count words{rig.panel, &ComparePanel::wordsChanged};
  rig.add(buoy(1));
  CHECK(rig.panel.refreshNote() == "Data are on their way");
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.panel.refreshNote().isEmpty());
  CHECK(words.times() > 0);
}

TEST_CASE("a row that failed says why, beside one without data",
          "[app][compare_panel]") {
  Rig rig{[](const HttpRequest& r) {
    const QString url = r.url.toString();
    if (url.contains(QStringLiteral("42001"))) {
      return json("no", 403);
    }
    return url.contains(QStringLiteral("42002")) ? json("Not Found", 404)
                                                 : any_buoy(r);
  }};
  rig.landed(buoy(1));
  rig.landed(buoy(2));
  rig.landed(buoy(3));
  CHECK(rig.kind(0) == RowKind::Problem);
  CHECK(rig.text(0, ComparePanel::StateTextRole) ==
        "NDBC turned the request down.");
  CHECK(rig.severity(0) == mov::app::Severity::Level::Failure);
  // The source once.
  CHECK(rig.text(0, ComparePanel::DetailRole) ==
        "NDBC turned the request down.");
  CHECK(rig.kind(1) == RowKind::NoLine);
  CHECK(rig.text(1, ComparePanel::StateTextRole) == "No data in this range");
  CHECK(rig.action(1) == RowAction::Retry);
  // The one that failed has not loaded; the one without data has.
  CHECK(rig.panel.loadedText() == "2 of 3 stations loaded");
  CHECK_FALSE(rig.panel.allLoaded());
  rig.remove('C');
  CHECK(rig.panel.noChartText() == "None of these stations has a line to draw");
  CHECK_FALSE(rig.panel.hasChart());
}

TEST_CASE("a member without predictions says that its data end today",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.landed(pensacola());
  rig.landed(river());
  CHECK(rig.text(1, ComparePanel::NoteRole).empty());
  const auto ms = [](mov::core::Time t) {
    return static_cast<qint64>(t.time_since_epoch().count());
  };
  const Count changes{rig.panel, &ComparePanel::dataChanged};
  REQUIRE(rig.panel.range()->setCustomRange(ms(test_now() - 24h),
                                            ms(test_now() + 48h)) ==
          mov::app::RangeField::RangeOutcome::Accepted);
  // The rows are of the range before until it settles, the note too.
  CHECK(rig.text(1, ComparePanel::NoteRole).empty());
  rig.time.advance(mov::app::CompareData::range_settle);
  CHECK(changes.times() > 0);
  REQUIRE(rig.land());
  CHECK(rig.text(0, ComparePanel::NoteRole).empty());
  CHECK(rig.text(1, ComparePanel::NoteRole) == "No data after today");
}

// ---- The header, the bar and the footer ----

TEST_CASE("the measure is one for all rows, and fetches nothing",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.landed(pensacola());
  const std::size_t sent = rig.sent();
  CHECK(ComparePanel::measureNames() ==
        QStringList{QStringLiteral("Observed"), QStringLiteral("Predicted"),
                    QStringLiteral("Residual")});
  CHECK(rig.panel.measureIndex() == 0);
  Lines titles;
  QObject::connect(&rig.panel, &ComparePanel::measureChanged, &rig.panel, [&] {
    titles.push_back(rig.panel.chartTitle().toStdString());
  });
  for (const int index : {1, 2, 2, -1, 3}) {
    rig.panel.setMeasureIndex(index);
  }
  CHECK(rig.panel.measureIndex() == 2);
  CHECK(titles == Lines{"Predicted", "Observed minus predicted"});
  CHECK(rig.feed.measure() ==
        mov::view::Measure{mov::view::SeriesMeasure::residual});
  CHECK(rig.sent() == sent);
}

TEST_CASE("the header names the quantity, or the measure when there are two",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  CHECK(rig.panel.title() == "Compare stations");
  CHECK(rig.panel.memberNames().isEmpty());
  CHECK(rig.panel.chartTitle().isEmpty());
  CHECK(rig.panel.unitLine().isEmpty());

  const Count words{rig.panel, &ComparePanel::wordsChanged};
  rig.add(pensacola());
  CHECK(words.times() > 0);
  CHECK(rig.panel.title() == "Observed");  // nothing is drawn yet
  CHECK(rig.panel.memberNames() == "Pensacola");
  CHECK(rig.panel.loadedText() == "0 of 1 station loaded");
  CHECK_FALSE(rig.panel.allLoaded());
  CHECK(rig.panel.noChartText() == "Loading the stations' data");
  CHECK_FALSE(rig.panel.hasChart());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.panel.title() == "Water level");
  CHECK(rig.panel.chartTitle() == "Observed");
  CHECK(rig.panel.unitLine() == "m above MSL");
  CHECK(rig.panel.loadedText() == "1 of 1 station loaded");
  CHECK(rig.panel.allLoaded());
  CHECK(rig.panel.noChartText().isEmpty());
  CHECK(rig.panel.hasChart());

  rig.landed(buoy(1));  // a wave height
  CHECK(rig.panel.title() == "Observed");
  CHECK(rig.panel.chartTitle() == "Water level");
  CHECK(rig.panel.memberNames() == "Pensacola, 42001");
}

TEST_CASE("a measure chosen while the units change waits for its lines",
          "[app][compare_panel]") {
  mov::test::GlobalPool pool{1};
  Rig rig;
  rig.install_coops();
  rig.landed(pensacola());
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  CHECK(rig.panel.noChartText().isEmpty());  // the lines before, for now
  CHECK(rig.panel.hasChart());
  rig.panel.setMeasureIndex(1);
  CHECK(rig.panel.noChartText() == "Loading the stations' data");
  CHECK_FALSE(rig.panel.hasChart());
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.panel.noChartText().isEmpty(); }, 30s));
  CHECK(rig.panel.unitLine() == "ft above MSL");
}

// ---- The highlight ----

TEST_CASE("one member is highlighted, until it is again or leaves",
          "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.panel.toggleHighlight(1);
  CHECK(rig.column(ComparePanel::HighlightedRole) == Lines{"false", "true"});
  CHECK(rig.text(1, ComparePanel::SentenceRole).ends_with("highlighted"));
  rig.panel.toggleHighlight(0);
  CHECK(rig.column(ComparePanel::HighlightedRole) == Lines{"true", "false"});
  rig.panel.toggleHighlight(0);
  CHECK(rig.column(ComparePanel::HighlightedRole) == Lines{"false", "false"});
  CHECK(rig.set.highlighted() == std::nullopt);
}

// ---- Details, and closing ----

TEST_CASE("a member's Details show what its row did, and end the mode",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  rig.query.chooseDatum(0);
  const auto choice = rig.query.request().station;
  rig.add(pensacola());
  rig.add(buoy(1));
  rig.selection.select(buoy(1));
  rig.panel.setComparing(true);

  int reveals = 0;
  QObject::connect(&rig.selection, &mov::app::Selection::revealRequested,
                   &rig.panel, [&] { ++reveals; });
  // Station mode begins with the station, not with the one before it.
  std::optional<StationRef> first;
  QObject::connect(&rig.panel, &ComparePanel::comparingChanged, &rig.panel,
                   [&] { first = rig.selection.station(); });
  rig.panel.openDetails(0);
  CHECK(rig.selection.station() == pensacola());
  CHECK(reveals == 1);
  CHECK(first == pensacola());
  CHECK(rig.query.request().station == choice);
  CHECK_FALSE(rig.panel.comparing());
  CHECK(rig.letters() == "AB");
}

TEST_CASE("closing ends the mode, and the set stays", "[app][compare_panel]") {
  Rig rig;
  rig.add(buoy(1));
  rig.selection.select(buoy(1));
  rig.panel.setComparing(true);
  rig.panel.close();
  CHECK_FALSE(rig.panel.comparing());
  CHECK_FALSE(rig.selection.active());
  CHECK(rig.letters() == "A");
}

TEST_CASE("the candidate's row says who it is, and why Add is off",
          "[app][compare_panel]") {
  Rig rig;
  rig.install_coops();
  rig.panel.setComparing(true);
  rig.selection.select(pensacola());
  CHECK(rig.panel.candidateDetail() == "NOAA CO-OPS · 8729840");
  CHECK(rig.panel.candidateNote().isEmpty());
  rig.selection.select(buoy(7));  // its id is its name
  CHECK(rig.panel.candidateDetail() == "NDBC");
  rig.fill();
  CHECK(rig.panel.candidateNote() ==
        "Compare holds 6 stations. Remove one to add this one.");
}

// ---- AppState ----

TEST_CASE("AppState's Range field reads the time of a selected file's data",
          "[app][query]") {
  mov::test::app::AppStateRig app{mov::test::app::active_stations};
  const mov::app::Query& query = *app.state->query();
  const QString preset = query.rangeText();
  app.state->selection()->select(in_layer(mov::test::app::add_project(
      *app.state->projectLayers(), "io/imeds/msl_small.imeds", "small.imeds")));
  REQUIRE(mov::test::drive_until(
      [&] {
        app.time.advance(0ms);
        return app.state->details()->has_chart();
      },
      30s));
  CHECK(query.rangeText().contains("2015"));
  app.state->selection()->clear();
  CHECK(query.rangeText() == preset);
}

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
  app.state->compare().set().add(pensacola());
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
