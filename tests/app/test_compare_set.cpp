// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare set (mov/app/compare_set.hpp; docs/chart-design.md §6.3): the
// slots a station joins and keeps, the refusals, members that are never the
// same one twice, the choice a member starts with, relisting and adopting,
// the candidate row and the panel's mode, removed project layers, and the
// order of the signals.

#include <QByteArray>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::AddRefused;
using mov::app::Candidate;
using mov::app::CompareSet;
using mov::app::Member;
using mov::app::MemberId;
using mov::test::must;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;
using mov::test::usgs::site;
using mov::test::usgs::site_id;
using mov::view::CompareSlot;
using mov::view::StationRef;

// A MemberId comes from a set only: none can be made up, or left blank.
static_assert(not std::default_initializable<MemberId>);
static_assert(not std::constructible_from<MemberId, std::uint64_t>);
static_assert(std::totally_ordered<MemberId>);

/// The six slots, A to F.
CompareSlot slot(char letter) {
  return must(CompareSlot::make(static_cast<std::size_t>(letter - 'A')));
}

StationRef pensacola() { return ref<Coops>("8729840"); }
StationRef panama_city() { return ref<Coops>("8729108"); }
StationRef river() { return ref<Usgs>("USGS-01646500"); }
/// Buoys no catalog lists: a member needs none.
StationRef buoy(int n) { return ref<Ndbc>(std::to_string(42000 + n)); }

/// Pensacola with other products than coops_stations() gives it: no
/// predictions, so the default choice cannot be kept.
std::shared_ptr<const mov::io::CoopsCatalog> pensacola_without_tides() {
  return catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola Bay", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute"],
           "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}}})"));
}

/// Texts as std::string, which a failed CHECK prints.
using Lines = std::vector<std::string>;

/// Every signal of a set, in the order they came: "added B".
struct Log {
  explicit Log(CompareSet& set) : set_{&set} {
    const auto note = [this](std::string what) {
      return [this, what = std::move(what)] { said.push_back(what); };
    };
    const auto note_member = [this](std::string what) {
      return [this, what = std::move(what)](MemberId id) {
        const auto at = set_->slot_of(id);
        said.push_back(std::format("{} {}", what,
                                   at ? std::string{at->letter()} : "gone"));
      };
    };
    const auto note_rows = [this](std::string what) {
      return [this, what = std::move(what)](const QModelIndex&, int first,
                                            int last) {
        said.push_back(std::format("{} {}-{}", what, first, last));
      };
    };
    QObject::connect(&set, &CompareSet::rowsInserted, &context,
                     note_rows("rowsInserted"));
    QObject::connect(&set, &CompareSet::rowsRemoved, &context,
                     note_rows("rowsRemoved"));
    QObject::connect(&set, &CompareSet::dataChanged, &context,
                     [this](const QModelIndex& first, const QModelIndex& last,
                            const QList<int>& roles) {
                       std::string line = std::format("dataChanged {}-{}",
                                                      first.row(), last.row());
                       for (const int role : roles) {
                         line +=
                             " " + set_->roleNames().value(role).toStdString();
                       }
                       said.push_back(std::move(line));
                     });
    QObject::connect(&set, &CompareSet::countChanged, &context,
                     note("countChanged"));
    QObject::connect(&set, &CompareSet::added, &context, note_member("added"));
    QObject::connect(&set, &CompareSet::removed, &context,
                     [this](const Member& member) {
                       said.emplace_back(set_->find(member.id) == nullptr
                                             ? "removed"
                                             : "removed, still in");
                     });
    QObject::connect(&set, &CompareSet::addRefused, &context,
                     [this](const StationRef&, AddRefused why) {
                       said.emplace_back(why == AddRefused::full
                                             ? "addRefused full"
                                             : "addRefused member");
                     });
    QObject::connect(&set, &CompareSet::shownChanged, &context,
                     note_member("shownChanged"));
    QObject::connect(&set, &CompareSet::choiceChanged, &context,
                     note_member("choiceChanged"));
    QObject::connect(&set, &CompareSet::comparingChanged, &context,
                     note("comparingChanged"));
    QObject::connect(&set, &CompareSet::candidateChanged, &context,
                     note("candidateChanged"));
  }

  /// What came since the last call.
  [[nodiscard]] Lines take() { return std::exchange(said, {}); }

  Lines said;
  QObject context;

 private:
  CompareSet* set_;
};

/// A set over the selection, the query, the catalogs and the project layers,
/// wired as AppState does.
struct Rig {
  Rig() {
    QObject::connect(&projects, &mov::app::ProjectLayerListModel::removed,
                     &selection, &mov::app::Selection::forget_layer);
    QObject::connect(&projects, &mov::app::ProjectLayerListModel::removed, &set,
                     &CompareSet::forget_layer);
  }

  /// Adds `station`, which must be let in; its slot's letter.
  char add(const StationRef& station) {
    const auto added = set.add(station);
    REQUIRE(added.has_value());
    return added->letter();
  }
  /// The member in slot `letter`, which must be taken.
  [[nodiscard]] Member member(char letter) const {
    return must(set.members()[slot(letter).index()]);
  }
  /// Six buoys, A to F.
  void fill() {
    for (const int n : {1, 2, 3, 4, 5, 6}) {
      add(buoy(n));
    }
  }
  /// `role` of every row.
  [[nodiscard]] Lines column(int role) const {
    Lines out;
    for (int row = 0; row < set.rowCount({}); ++row) {
      out.push_back(set.data(set.index(row), role).toString().toStdString());
    }
    return out;
  }
  /// The letters of the rows, "ACD".
  [[nodiscard]] std::string letters() const {
    std::string out;
    for (const std::string& letter : column(CompareSet::LetterRole)) {
      out += letter;
    }
    return out;
  }

  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::Query query{selection, layers, time, display};
  CompareSet set{selection, query, {.catalogs = layers, .projects = projects}};
};

}  // namespace

// ---- Slots ----

TEST_CASE("a station joins in the lowest free slot and keeps it",
          "[app][compare_set]") {
  Rig rig;
  CHECK(rig.set.count() == 0);
  CHECK(rig.set.capacity() == 6);
  CHECK(rig.add(buoy(1)) == 'A');
  CHECK(rig.add(river()) == 'B');
  CHECK(rig.add(buoy(3)) == 'C');
  const MemberId third = rig.member('C').id;

  rig.set.remove(1);  // B, the river
  CHECK(rig.set.count() == 2);
  CHECK_FALSE(rig.set.slot_of(river()).has_value());
  // C is the second row now, and still C.
  CHECK(rig.letters() == "AC");
  CHECK(rig.member('C').id == third);
  CHECK(rig.set.slot_of(third) == slot('C'));
  CHECK(rig.set.slot_of(buoy(3)) == slot('C'));

  // The gap is filled first, then the next slot after the last.
  CHECK(rig.add(buoy(4)) == 'B');
  CHECK(rig.add(buoy(5)) == 'D');
  CHECK(rig.letters() == "ABCD");
}

TEST_CASE("a station that comes back is another member", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  const MemberId first = rig.member('A').id;
  rig.set.remove(0);
  CHECK(rig.set.find(first) == nullptr);
  CHECK_FALSE(rig.set.slot_of(first).has_value());

  CHECK(rig.add(buoy(1)) == 'A');
  const MemberId second = rig.member('A').id;
  CHECK(second != first);
  CHECK(rig.set.find(first) == nullptr);
  const Member* const found = rig.set.find(second);
  REQUIRE(found != nullptr);
  CHECK(*found == rig.member('A'));
}

TEST_CASE("the set refuses a member and a seventh station",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  Log log{rig.set};
  const auto before = rig.set.members();
  CHECK(rig.set.add(buoy(1)) == std::unexpected{AddRefused::already_member});
  CHECK(rig.set.members() == before);
  CHECK(log.take() == Lines{"addRefused member"});

  for (const int n : {2, 3, 4, 5, 6}) {
    rig.add(buoy(n));
  }
  static_cast<void>(log.take());
  const auto full = rig.set.members();
  CHECK(rig.set.add(buoy(7)) == std::unexpected{AddRefused::full});
  // A member is refused as one, full or not.
  CHECK(rig.set.add(buoy(6)) == std::unexpected{AddRefused::already_member});
  CHECK(rig.set.members() == full);
  CHECK(log.take() == Lines{"addRefused full", "addRefused member"});
}

TEST_CASE("a refusal says which station", "[app][compare_set]") {
  Rig rig;
  rig.fill();
  std::optional<StationRef> refused;
  QObject::connect(
      &rig.set, &CompareSet::addRefused, &rig.set,
      [&](const StationRef& station, AddRefused) { refused = station; });
  rig.set.toggle(buoy(7));
  CHECK(refused == buoy(7));
}

TEST_CASE("toggle adds a station and takes a member out",
          "[app][compare_set]") {
  Rig rig;
  rig.set.toggle(buoy(1));
  rig.set.toggle(buoy(2));
  CHECK(rig.letters() == "AB");
  rig.set.toggle(buoy(1));
  CHECK(rig.letters() == "B");
  CHECK(rig.set.slot_of(buoy(2)) == slot('B'));

  for (const int n : {3, 4, 5, 6, 7}) {
    rig.set.toggle(buoy(n));
  }
  Log log{rig.set};
  rig.set.toggle(buoy(8));  // full
  CHECK(log.take() == Lines{"addRefused full"});
  rig.set.toggle(buoy(7));  // full, but a member can leave
  CHECK(rig.set.count() == 5);
}

// ---- The rows ----

TEST_CASE("a member's row", "[app][compare_set]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.add(buoy(1));
  rig.add(pensacola());
  rig.set.remove(0);
  rig.add(river());

  // In slot order, whatever the order they joined in.
  CHECK(rig.column(CompareSet::LetterRole) == Lines{"A", "B"});
  CHECK(rig.column(CompareSet::SlotRole) == Lines{"0", "1"});
  // No catalog has the river: its id stands for its name.
  CHECK(rig.column(CompareSet::NameRole) ==
        Lines{"USGS-01646500", "Pensacola"});
  CHECK(rig.column(CompareSet::SourceNameRole) == Lines{"USGS", "NOAA CO-OPS"});
  CHECK(rig.column(CompareSet::ShownRole) == Lines{"true", "true"});
  CHECK_FALSE(rig.set.data(rig.set.index(2), CompareSet::NameRole).isValid());
  CHECK_FALSE(rig.set.data(rig.set.index(0), Qt::DisplayRole).isValid());
  CHECK(rig.set.rowCount(rig.set.index(0)) == 0);
  const QList<QByteArray> roles = rig.set.roleNames().values();
  for (const char* const role :
       {"slot", "letter", "name", "sourceName", "shown"}) {
    CHECK(roles.contains(QByteArray{role}));
  }
}

TEST_CASE("hiding a row is the member's, until it leaves",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  Log log{rig.set};
  rig.set.setShown(1, false);
  CHECK(log.take() == Lines{"dataChanged 1-1 shown", "shownChanged B"});
  CHECK_FALSE(rig.member('B').shown);
  CHECK(rig.member('A').shown);
  rig.set.setShown(1, false);  // hidden already
  CHECK(log.take().empty());

  // It moves up a row with its member.
  rig.set.remove(0);
  CHECK(rig.column(CompareSet::ShownRole) == Lines{"false"});
  // The same station again starts shown.
  rig.set.remove(0);
  rig.add(buoy(2));
  CHECK(rig.member('A').shown);
}

TEST_CASE("a row that is not there changes nothing", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  Log log{rig.set};
  const auto before = rig.set.members();
  for (const int row : {-1, 1, 6}) {
    rig.set.remove(row);
    rig.set.setShown(row, false);
  }
  CHECK(rig.set.members() == before);
  CHECK(log.take().empty());
}

// ---- The choice ----

TEST_CASE("the selected station joins with the user's choice",
          "[app][compare_set]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.selection.select(pensacola());
  const auto datum = rig.query.datumMenu()->chosenLabel();
  rig.query.chooseDatum(0);
  REQUIRE(rig.query.datumMenu()->chosenLabel() != datum);
  rig.add(pensacola());
  CHECK(mov::view::station_choice(rig.member('A').choice) ==
        rig.query.request().station);

  // Later edits are the query's alone.
  const mov::view::MemberChoice joined = rig.member('A').choice;
  rig.query.chooseDatum(1);
  CHECK(rig.member('A').choice == joined);
  CHECK(mov::view::station_choice(joined) != rig.query.request().station);
}

TEST_CASE("a station that is not selected joins with its defaults",
          "[app][compare_set]") {
  Rig rig;
  const auto catalog = mov::test::app::coops_stations();
  rig.layers.install<Coops>(layer_of<Coops>(catalog));
  rig.selection.select(pensacola());
  rig.query.chooseDatum(0);
  for (const StationRef& station : {panama_city(), river(), buoy(1)}) {
    const auto choice = rig.member(rig.add(station)).choice;
    CHECK(choice == mov::view::start_member(station, catalog.get()));
    CHECK(mov::view::station_of(choice) == station);
  }
}

TEST_CASE("a new catalog relists the members", "[app][compare_set]") {
  Rig rig;
  // Before any catalog: nothing to choose from yet.
  rig.add(pensacola());
  rig.add(buoy(1));
  rig.add(panama_city());
  REQUIRE(
      std::holds_alternative<mov::view::CoopsUnlisted>(rig.member('A').choice));
  const MemberId id = rig.member('A').id;
  rig.set.setComparing(true);
  Log log{rig.set};

  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  CHECK(log.take() == Lines{"dataChanged 0-2 name", "choiceChanged A",
                            "choiceChanged C", "candidateChanged"});
  CHECK(std::holds_alternative<mov::view::CoopsChoice>(rig.member('A').choice));
  CHECK(rig.member('A').id == id);

  // Another network's: only the names may differ.
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  CHECK(log.take() == Lines{"dataChanged 0-2 name", "candidateChanged"});

  // One that offers less, and lacks Panama City: both stay.
  rig.layers.install<Coops>(layer_of<Coops>(pensacola_without_tides()));
  CHECK(log.take() == Lines{"dataChanged 0-2 name", "choiceChanged A",
                            "choiceChanged C", "candidateChanged"});
  CHECK(rig.set.data(rig.set.index(0), CompareSet::NameRole) ==
        "Pensacola Bay");
  CHECK(
      std::holds_alternative<mov::view::CoopsUnlisted>(rig.member('C').choice));
  CHECK(rig.set.slot_of(panama_city()) == slot('C'));
}

TEST_CASE("a catalog for an empty set", "[app][compare_set]") {
  Rig rig;
  Log log{rig.set};
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  CHECK(log.take().empty());
}

TEST_CASE("a member adopts its site's series", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(river());
  const MemberId id = rig.member('B').id;
  REQUIRE(mov::view::series_pending(
      mov::view::station_choice(rig.member('B').choice)));
  rig.set.setComparing(true);
  Log log{rig.set};

  const Member* const adopted =
      rig.set.adopt(id, site_id("USGS-01646500"),
                    site({{.id = 'a', .code = "00065"}}), rig.time.now());
  REQUIRE(adopted != nullptr);
  CHECK(*adopted == rig.member('B'));
  CHECK_FALSE(
      mov::view::series_pending(mov::view::station_choice(adopted->choice)));
  // Its fetch called it, so nothing may lead back to that fetch.
  CHECK(log.take().empty());
}

TEST_CASE("adopt judges the series by the fetch's day", "[app][compare_set]") {
  // A gage height that ended long before one `now` and not before the other.
  using namespace std::chrono_literals;
  const std::chrono::sys_days last{2020y / 6 / 1};
  const auto dormant_at = [&](std::chrono::sys_days today) {
    Rig rig;
    rig.add(river());
    const Member* const member =
        rig.set.adopt(rig.member('A').id, site_id("USGS-01646500"),
                      site({{.id = 'a', .code = "00060"},
                            {.id = 'b', .code = "00065", .last = last}}),
                      mov::core::Time{today});
    REQUIRE(member != nullptr);
    const auto rows =
        mov::view::product_menu(mov::view::station_choice(member->choice)).rows;
    return std::ranges::count_if(rows, &mov::view::MenuRow::dormant);
  };
  CHECK(dormant_at(last) == 0);
  CHECK(dormant_at(last + std::chrono::days{2000}) == 1);
}

TEST_CASE("series for a member that left, or for another site",
          "[app][compare_set]") {
  Rig rig;
  rig.add(river());
  rig.add(buoy(1));
  const auto series = [] { return site({{.id = 'a', .code = "00065"}}); };
  const auto before = rig.set.members();
  const auto now = rig.time.now();
  CHECK(rig.set.adopt(rig.member('A').id, site_id("USGS-02037500"), series(),
                      now) == nullptr);
  CHECK(rig.set.adopt(rig.member('B').id, site_id("USGS-01646500"), series(),
                      now) == nullptr);
  CHECK(rig.set.members() == before);

  // Gone and back in the same slot: the late series are the old member's.
  const MemberId old = rig.member('A').id;
  rig.set.remove(0);
  rig.add(river());
  CHECK(rig.set.adopt(old, site_id("USGS-01646500"), series(), now) == nullptr);
  CHECK(mov::view::series_pending(
      mov::view::station_choice(rig.member('A').choice)));
}

// ---- The mode and the candidate ----

TEST_CASE("the selected station is the candidate while comparing",
          "[app][compare_set]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.selection.select(pensacola());
  CHECK_FALSE(rig.set.comparing());
  CHECK_FALSE(rig.set.candidate().has_value());
  CHECK_FALSE(rig.set.hasCandidate());
  CHECK(rig.set.candidateName().isEmpty());
  CHECK(rig.set.candidateLetter().isEmpty());

  rig.set.setComparing(true);  // with an empty set too
  CHECK(rig.set.candidate() ==
        Candidate{.station = pensacola(), .slot = slot('A')});
  CHECK(rig.set.hasCandidate());
  CHECK(rig.set.candidateName() == "Pensacola");
  CHECK(rig.set.candidateLetter() == "A");

  // Another station by a plain click: the set stays.
  rig.add(buoy(1));
  rig.selection.select(panama_city());
  CHECK(rig.set.candidate() ==
        Candidate{.station = panama_city(), .slot = slot('B')});
  CHECK(rig.letters() == "A");

  rig.set.addCandidate();
  CHECK(rig.set.slot_of(panama_city()) == slot('B'));
  CHECK_FALSE(rig.set.candidate().has_value());
  rig.set.addCandidate();  // none
  CHECK(rig.set.count() == 2);

  // The selected member leaves: a candidate again.
  rig.set.remove(1);
  CHECK(rig.set.candidate() ==
        Candidate{.station = panama_city(), .slot = slot('B')});
  rig.selection.clear();
  CHECK_FALSE(rig.set.candidate().has_value());
}

TEST_CASE("a candidate at six stations has no slot", "[app][compare_set]") {
  Rig rig;
  rig.fill();
  rig.set.setComparing(true);
  rig.selection.select(buoy(7));
  CHECK(rig.set.candidate() ==
        Candidate{.station = buoy(7), .slot = std::nullopt});
  CHECK(rig.set.hasCandidate());
  CHECK(rig.set.candidateLetter().isEmpty());
  Log log{rig.set};
  rig.set.addCandidate();
  CHECK(log.take() == Lines{"addRefused full"});

  rig.set.remove(3);
  CHECK(rig.set.candidateLetter() == "D");
}

TEST_CASE("the candidate joins with the user's choice", "[app][compare_set]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(mov::test::app::coops_stations()));
  rig.selection.select(pensacola());
  rig.query.chooseDatum(0);
  rig.set.setComparing(true);
  rig.set.addCandidate();
  CHECK(mov::view::station_choice(rig.member('A').choice) ==
        rig.query.request().station);
}

TEST_CASE("the mode changes neither the set nor the selection",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.selection.select(buoy(2));
  Log log{rig.set};
  rig.set.setComparing(true);
  CHECK(log.take() == Lines{"comparingChanged", "candidateChanged"});
  rig.set.setComparing(true);
  CHECK(log.take().empty());
  rig.set.setComparing(false);
  CHECK(log.take() == Lines{"comparingChanged", "candidateChanged"});
  CHECK(rig.letters() == "A");
  CHECK(rig.selection.current() == buoy(2));
}

// ---- Project layers ----

TEST_CASE("a project station joins, and leaves with its layer",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId kept = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", "kept.imeds");
  const mov::view::LayerId gone = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", "gone.imeds");
  const StationRef in_kept =
      mov::view::ProjectStationRef{.layer = kept, .station = 0};
  const StationRef in_gone =
      mov::view::ProjectStationRef{.layer = gone, .station = 0};
  rig.add(in_gone);
  rig.add(buoy(1));
  rig.add(in_kept);
  CHECK(rig.column(CompareSet::SourceNameRole) ==
        Lines{"gone.imeds", "NDBC", "kept.imeds"});
  CHECK(std::holds_alternative<mov::view::ProjectStation>(
      rig.member('A').choice));

  // The selected member of a removed layer is never a candidate: the
  // selection lets go of it first.
  rig.selection.select(in_gone);
  rig.set.setComparing(true);
  bool seen = false;
  QObject::connect(&rig.set, &CompareSet::candidateChanged, &rig.set,
                   [&] { seen = seen or rig.set.hasCandidate(); });
  rig.projects.remove(1);
  CHECK(rig.letters() == "BC");
  CHECK(rig.set.slot_of(in_kept) == slot('C'));
  CHECK_FALSE(seen);
}

TEST_CASE("every station of a removed layer leaves", "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId layer{7};
  rig.add(mov::view::ProjectStationRef{.layer = layer, .station = 0});
  rig.add(buoy(1));
  rig.add(mov::view::ProjectStationRef{.layer = layer, .station = 3});
  Log log{rig.set};
  rig.set.forget_layer(mov::view::LayerId{8});
  CHECK(log.take().empty());
  rig.set.forget_layer(layer);
  CHECK(rig.letters() == "B");
  CHECK(log.take() == Lines{"rowsRemoved 0-0", "countChanged", "removed",
                            "rowsRemoved 1-1", "countChanged", "removed"});
}

// ---- Signals ----

TEST_CASE("the order of the signals when stations join and leave",
          "[app][compare_set]") {
  Rig rig;
  Log log{rig.set};
  rig.add(buoy(1));
  CHECK(log.take() == Lines{"rowsInserted 0-0", "countChanged", "added A"});

  rig.set.setComparing(true);
  static_cast<void>(log.take());
  rig.add(buoy(2));
  rig.add(buoy(3));
  CHECK(log.take() == Lines{"rowsInserted 1-1", "countChanged", "added B",
                            "candidateChanged", "rowsInserted 2-2",
                            "countChanged", "added C", "candidateChanged"});
  rig.set.remove(1);
  CHECK(log.take() == Lines{"rowsRemoved 1-1", "countChanged", "removed",
                            "candidateChanged"});
  rig.add(buoy(4));  // B, between A and C
  CHECK(log.take() == Lines{"rowsInserted 1-1", "countChanged", "added B",
                            "candidateChanged"});
  rig.selection.select(buoy(5));
  CHECK(log.take() == Lines{"candidateChanged"});
  rig.set.setComparing(false);
  static_cast<void>(log.take());
  rig.selection.clear();
  CHECK(log.take().empty());
}

TEST_CASE("the set is as it will be from the first signal on",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  std::vector<int> counts;
  Lines letters;
  const auto look = [&] {
    counts.push_back(rig.set.count());
    letters.push_back(rig.letters());
  };
  QObject::connect(&rig.set, &CompareSet::rowsInserted, &rig.set, look);
  QObject::connect(&rig.set, &CompareSet::rowsRemoved, &rig.set, look);
  QObject::connect(&rig.set, &CompareSet::countChanged, &rig.set, look);
  rig.add(buoy(2));
  rig.set.remove(0);
  CHECK(counts == std::vector{2, 2, 1, 1});
  CHECK(letters == Lines{"AB", "AB", "B", "B"});
}

TEST_CASE("removed hands over the member that left", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.set.setShown(0, false);
  const Member before = rig.member('A');
  std::optional<Member> left;
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set,
                   [&](const Member& member) { left = member; });
  rig.set.remove(0);
  CHECK(left == before);
}

TEST_CASE("a slot may change the set in turn", "[app][compare_set]") {
  Rig rig;
  SECTION("a member removed as it joins") {
    QObject::connect(&rig.set, &CompareSet::added, &rig.set, [&](MemberId id) {
      if (rig.set.slot_of(id) == slot('B')) {
        rig.set.remove(1);
      }
    });
    Log log{rig.set};  // connected after: it hears of the removal first
    rig.add(buoy(1));
    static_cast<void>(log.take());
    CHECK(rig.set.add(buoy(2)) == slot('B'));
    CHECK(rig.letters() == "A");
    CHECK(log.take() == Lines{"rowsInserted 1-1", "countChanged",
                              "rowsRemoved 1-1", "countChanged", "removed",
                              "added gone"});
  }
  SECTION("a member removed while the others are relisted") {
    rig.add(pensacola());
    rig.add(panama_city());
    QObject::connect(&rig.set, &CompareSet::choiceChanged, &rig.set,
                     [&](MemberId id) {
                       if (rig.set.slot_of(id) == slot('A')) {
                         rig.set.remove(1);
                       }
                     });
    std::vector<MemberId> told;
    QObject::connect(&rig.set, &CompareSet::choiceChanged, &rig.set,
                     [&](MemberId id) { told.push_back(id); });
    const MemberId stays = rig.member('A').id;
    rig.layers.install<Coops>(
        layer_of<Coops>(mov::test::app::coops_stations()));
    CHECK(rig.letters() == "A");
    // The one that left is not spoken of again.
    CHECK(told == std::vector{stays});
  }
}

TEST_CASE("AppState's set hears of the selection, the catalogs and the layers",
          "[app][compare_set]") {
  mov::test::app::AppStateRig app{mov::test::app::active_stations};
  CompareSet& set = *app.state->compareSet();
  mov::app::ProjectLayerListModel& projects = *app.state->projectLayers();
  const mov::view::LayerId layer = mov::test::app::add_project(
      projects, "io/imeds/msl_small.imeds", "small.imeds");
  const StationRef station =
      mov::view::ProjectStationRef{.layer = layer, .station = 0};
  set.setComparing(true);
  app.state->selection()->select(station);
  CHECK(set.candidate() == Candidate{.station = station, .slot = slot('A')});
  set.addCandidate();
  REQUIRE(set.add(pensacola()).has_value());
  app.state->stationLayers()->install<Coops>(
      layer_of<Coops>(mov::test::app::coops_stations()));
  CHECK(set.data(set.index(1), CompareSet::NameRole) == "Pensacola");

  bool offered = false;
  QObject::connect(&set, &CompareSet::candidateChanged, &set,
                   [&] { offered = offered or set.hasCandidate(); });
  projects.remove(0);
  CHECK(set.count() == 1);
  CHECK_FALSE(offered);
}
