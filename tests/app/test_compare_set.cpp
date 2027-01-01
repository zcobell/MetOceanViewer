// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare set (mov/app/compare_set.hpp; docs/chart-design.md §6.3): the
// slots a station joins and keeps, the refusals, members that are never the
// same one twice, all of them taken out and put back, the choice a member
// starts with, relisting and adopting, removed project layers, and what is true
// when a signal comes.

#include <QObject>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <concepts>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_test_support.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::AddRefused;
using mov::app::CompareSet;
using mov::app::KeptMembers;
using mov::app::Member;
using mov::app::MemberId;
using mov::test::must;
using mov::test::app::buoy;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::in_layer;
using mov::test::app::layer_of;
using mov::test::app::Lines;
using mov::test::app::Ndbc;
using mov::test::app::panama_city;
using mov::test::app::pensacola;
using mov::test::app::river;
using mov::test::app::slot;
using mov::test::usgs::site;
using mov::test::usgs::site_id;
using mov::view::CompareSlot;
using mov::view::station_choice;
using mov::view::StationRef;
namespace view = mov::view;
using Rig = mov::test::app::CompareRig;

// A MemberId comes from a set only: none can be made up, or left blank.
static_assert(not std::default_initializable<MemberId>);
static_assert(not std::constructible_from<MemberId, std::uint64_t>);
static_assert(std::totally_ordered<MemberId>);

/// A CO-OPS catalog of Pensacola alone, with `capabilities`.
std::shared_ptr<const mov::io::CoopsCatalog> pensacola_with(
    std::string_view capabilities) {
  return catalog_of<Coops>(catalog_text(
      "noaa_coops",
      std::format(
          R"({{"id": "8729840", "name": "Pensacola Bay", "lon": -87.2112, "lat": 30.4044, "coops": {}}})",
          capabilities)));
}

/// Pensacola with other products than coops_stations() gives it: no
/// predictions, so the default choice cannot be kept.
std::shared_ptr<const mov::io::CoopsCatalog> pensacola_without_tides() {
  return pensacola_with(R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
}

/// What a set tells, "added B", and that each signal runs with notifying().
class Log {
 public:
  explicit Log(CompareSet& set) : set_{&set} {
    QObject::connect(&set, &CompareSet::added, &context_,
                     [this](const Member&, CompareSlot at) {
                       note(std::format("added {}", at.letter()));
                     });
    QObject::connect(&set, &CompareSet::removed, &context_,
                     [this](const Member&, CompareSlot at) {
                       note(std::format("removed {}", at.letter()));
                     });
    QObject::connect(
        &set, &CompareSet::addRefused, &context_,
        [this](const StationRef&, AddRefused) { note("addRefused"); });
    QObject::connect(&set, &CompareSet::shownChanged, &context_,
                     [this](MemberId id) { note("shownChanged", id); });
    QObject::connect(&set, &CompareSet::highlightedChanged, &context_, [this] {
      if (const auto id = set_->highlighted()) {
        note("highlighted", *id);
      } else {
        note("none highlighted");
      }
    });
    QObject::connect(&set, &CompareSet::choiceChanged, &context_,
                     [this](MemberId id) { note("choiceChanged", id); });
    QObject::connect(
        &set, &CompareSet::cleared, &context_,
        [this](std::size_t n) { note(std::format("{} cleared", n)); });
    QObject::connect(
        &set, &CompareSet::restored, &context_,
        [this](std::size_t n) { note(std::format("{} restored", n)); });
  }

  /// What came since the last clear().
  [[nodiscard]] const Lines& said() const noexcept { return said_; }
  void clear() { said_.clear(); }

 private:
  void note(std::string what) {
    CHECK(set_->notifying());
    said_.push_back(std::move(what));
  }
  void note(std::string_view what, MemberId id) {
    note(std::format("{} {}", what, must(set_->slot_of(id)).letter()));
  }

  CompareSet* set_;
  Lines said_;
  QObject context_;
};

/// Every refusal of a set, "full".
class Refusals {
 public:
  explicit Refusals(CompareSet& set) {
    QObject::connect(&set, &CompareSet::addRefused, &context_,
                     [this](const StationRef& station, AddRefused why) {
                       said.emplace_back(station, why);
                     });
  }
  std::vector<std::pair<StationRef, AddRefused>> said;

 private:
  QObject context_;
};

/// The request a member's fetch would make, over the Query's range.
mov::view::EditedRequest request_of(const Rig& rig, const Member& member) {
  mov::view::RequestState state = rig.query.request();
  state.station = station_choice(member.choice);
  return mov::view::edited_request(state, rig.time.now());
}

}  // namespace

// ---- Slots ----

TEST_CASE("a station joins in the lowest free slot and keeps it",
          "[app][compare_set]") {
  Rig rig;
  CHECK(rig.letters().empty());
  CHECK(rig.add(buoy(1)) == 'A');
  CHECK(rig.add(river()) == 'B');
  CHECK(rig.add(buoy(3)) == 'C');
  const MemberId third = rig.member('C').id;

  rig.remove('B');
  CHECK(rig.letters() == "AC");
  CHECK_FALSE(rig.set.slot_of(river()).has_value());
  CHECK(rig.member('C').id == third);
  CHECK(rig.set.slot_of(third) == slot('C'));
  CHECK(rig.set.slot_of(buoy(3)) == slot('C'));

  // The gap is filled first, then the next slot after the last.
  CHECK(rig.add(buoy(4)) == 'B');
  CHECK(rig.add(buoy(5)) == 'D');
}

TEST_CASE("a station that comes back is another member", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  const MemberId first = rig.member('A').id;
  rig.set.remove(first);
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

TEST_CASE("a member and a seventh station are refused", "[app][compare_set]") {
  Rig rig;
  rig.fill();
  const auto before = rig.set.members();
  const Refusals refusals{rig.set};
  // place_for says it beforehand, and tells nobody.
  CHECK(rig.set.place_for(buoy(7)) == std::unexpected{AddRefused::full});
  // A member is refused as one, full or not.
  CHECK(rig.set.place_for(buoy(6)) ==
        std::unexpected{AddRefused::already_member});
  CHECK(refusals.said.empty());

  rig.set.add(buoy(7));
  rig.set.add(buoy(6));
  CHECK(rig.set.members() == before);
  CHECK(refusals.said ==
        std::vector{std::pair{buoy(7), AddRefused::full},
                    std::pair{buoy(6), AddRefused::already_member}});
}

TEST_CASE("place_for names the slot that add gives", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  CHECK(rig.set.place_for(buoy(3)) == slot('C'));
  rig.remove('A');
  CHECK(rig.set.place_for(buoy(3)) == slot('A'));
  CHECK(rig.letters() == "B");
  CHECK(rig.add(buoy(3)) == 'A');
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
  const Refusals refusals{rig.set};
  rig.set.toggle(buoy(8));
  CHECK(refusals.said == std::vector{std::pair{buoy(8), AddRefused::full}});
  rig.set.toggle(buoy(7));  // full, but a member can leave
  CHECK(rig.letters() == "ABCDE");
}

TEST_CASE("a hidden member stays hidden until it leaves",
          "[app][compare_set]") {
  Rig rig;
  rig.add(pensacola());
  rig.add(river());
  rig.set.set_shown(rig.member('A').id, false);
  rig.set.set_shown(rig.member('B').id, false);

  rig.install_coops();
  REQUIRE(
      std::holds_alternative<mov::view::CoopsChoice>(rig.member('A').choice));
  CHECK_FALSE(rig.member('A').shown);
  REQUIRE(rig.set.adopt(rig.member('B').id, site_id("USGS-01646500"),
                        site({{.id = 'a', .code = "00065"}}),
                        rig.time.now()) != nullptr);
  CHECK_FALSE(rig.member('B').shown);

  // The same station again starts shown.
  rig.remove('A');
  rig.add(pensacola());
  CHECK(rig.member('A').shown);
}

TEST_CASE("a member that has left can be neither removed nor hidden",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  const MemberId gone = rig.member('A').id;
  rig.set.remove(gone);
  rig.add(buoy(2));  // in the same slot
  const auto before = rig.set.members();
  const Log log{rig.set};
  rig.set.remove(gone);
  rig.set.set_shown(gone, false);
  CHECK(rig.set.members() == before);
  CHECK(log.said().empty());
}

// ---- All of them ----

TEST_CASE("a cleared set gives back what it held, for the same slots",
          "[app][compare_set]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  rig.query.chooseDatum(0);
  rig.add(buoy(1));
  rig.add(pensacola());  // with the user's datum
  rig.add(river());
  rig.add(buoy(2));
  rig.remove('A');
  rig.set.set_shown(rig.member('C').id, false);
  const auto before = rig.set.members();

  const KeptMembers kept = rig.set.clear();
  CHECK(rig.letters().empty());
  rig.set.put_back(kept);
  CHECK(rig.letters() == "BCD");
  for (const char letter : {'B', 'C', 'D'}) {
    CAPTURE(letter);
    const Member was = must(before[slot(letter).index()]);
    const Member is = rig.member(letter);
    CHECK(is.choice == was.choice);
    CHECK(is.shown == was.shown);
    CHECK(is.id != was.id);  // another stay
    CHECK(rig.set.find(was.id) == nullptr);
  }
  CHECK(rig.add(buoy(3)) == 'A');
}

TEST_CASE("what a session kept gets its menus from the installed catalog",
          "[app][compare_set]") {
  const view::SavedChoice saved = view::SavedCoops{
      .station = mov::test::providers::station<Coops>("8729840"),
      .wish = view::CoopsWish{
          .product =
              mov::core::coops::PredictedLevel{
                  .interval = mov::core::coops::PredictionInterval::sixty},
          .datum = mov::core::coops::Datum::mhhw,
          .datum_by = view::DatumBy::user}};
  KeptMembers kept;
  kept[slot('B').index()] =
      mov::app::KeptMember{.choice = view::from_saved(saved), .shown = true};
  Rig rig;
  const bool catalog_first = GENERATE(true, false);
  INFO("catalog first " << catalog_first);
  if (catalog_first) {
    rig.install_coops();
  }
  rig.set.put_back(kept);
  CHECK(view::saved_choice(rig.member('B').choice) == saved);
  if (not catalog_first) {
    CHECK(std::holds_alternative<view::CoopsUnlisted>(rig.member('B').choice));
    rig.install_coops();
  }
  CHECK(std::holds_alternative<view::CoopsChoice>(rig.member('B').choice));
  CHECK(view::saved_choice(rig.member('B').choice) == saved);
}

TEST_CASE("clearing and putting back each change all, then tell",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  rig.set.highlight(rig.member('B').id);
  Log log{rig.set};
  Lines at_each;
  const auto see = [&] { at_each.push_back(rig.letters()); };
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set, see);
  QObject::connect(&rig.set, &CompareSet::added, &rig.set, see);

  const KeptMembers kept = rig.set.clear();
  CHECK(log.said() ==
        Lines{"none highlighted", "removed A", "removed B", "2 cleared"});
  CHECK(at_each == Lines{"", ""});
  log.clear();
  at_each.clear();
  rig.set.put_back(kept);
  CHECK(log.said() == Lines{"added A", "added B", "2 restored"});
  CHECK(at_each == Lines{"AB", "AB"});
  CHECK(rig.set.highlighted() == std::nullopt);
}

TEST_CASE("one signal each says that the user let a station in or took it out",
          "[app][compare_set]") {
  Rig rig;
  int by_itself = 0;
  QObject::connect(&rig.set, &CompareSet::letIn, &rig.set,
                   [&](const StationRef& station, CompareSlot at) {
                     CHECK(rig.set.slot_of(station) == at);
                     ++by_itself;
                   });
  QObject::connect(&rig.set, &CompareSet::takenOut, &rig.set,
                   [&] { ++by_itself; });
  rig.set.add(buoy(1));
  rig.set.toggle(buoy(2));
  CHECK(by_itself == 2);
  rig.set.put_back(rig.set.clear());
  CHECK(by_itself == 2);
}

TEST_CASE("nothing to clear, or no room to put back, changes nothing",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  const KeptMembers kept = rig.set.clear();
  const Log log{rig.set};
  CHECK(rig.set.clear() == KeptMembers{});
  rig.set.put_back(KeptMembers{});
  CHECK(log.said().empty());
  rig.add(buoy(3));
  rig.set.put_back(kept);
  CHECK(rig.letters() == "A");
  CHECK(rig.set.slot_of(buoy(3)) == slot('A'));
}

TEST_CASE("a station whose layer went is not put back", "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId gone = rig.add_layer("gone.imeds");
  rig.add(in_layer(gone));
  rig.add(buoy(1));
  const KeptMembers kept = rig.set.clear();
  rig.projects.remove(0);
  rig.set.put_back(kept);
  CHECK(rig.letters() == "B");
}

// ---- The choice ----

TEST_CASE("one member at most is highlighted", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(buoy(2));
  const MemberId a = rig.member('A').id;
  const MemberId b = rig.member('B').id;
  CHECK(rig.set.highlighted() == std::nullopt);
  const Log log{rig.set};
  rig.set.highlight(a);
  CHECK(rig.set.highlighted() == a);
  rig.set.highlight(b);
  CHECK(rig.set.highlighted() == b);
  rig.set.highlight(b);  // it is
  rig.set.set_shown(b, false);
  CHECK(rig.set.highlighted() == b);
  rig.set.highlight(std::nullopt);
  CHECK(rig.set.highlighted() == std::nullopt);
  CHECK(log.said() == Lines{"highlighted A", "highlighted B", "shownChanged B",
                            "none highlighted"});
}

TEST_CASE("a member that leaves is not highlighted when it is told of",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("gone.imeds");
  rig.add(in_layer(layer, 0));
  rig.add(in_layer(layer, 1));
  rig.add(buoy(1));
  const MemberId second = rig.member('B').id;
  Log log{rig.set};
  SECTION("another leaves") {
    rig.set.highlight(second);
    rig.remove('C');
    CHECK(rig.set.highlighted() == second);
    CHECK(log.said() == Lines{"highlighted B", "removed C"});
  }
  SECTION("it leaves with its layer") {
    rig.set.highlight(second);
    log.clear();
    rig.projects.remove(0);
    rig.set.forget_layer(layer);
    CHECK(rig.set.highlighted() == std::nullopt);
    CHECK(log.said() == Lines{"none highlighted", "removed A", "removed B"});
  }
  SECTION("it leaves with all layers, and the buoy stays") {
    rig.set.highlight(second);
    log.clear();
    rig.set.forget_layers();
    CHECK(log.said() == Lines{"none highlighted", "removed A", "removed B"});
    CHECK(mov::view::station_of(rig.member('C').choice) == buoy(1));
  }
  SECTION("one that has left is not highlighted") {
    rig.remove('B');
    log.clear();
    rig.set.highlight(rig.member('C').id);
    rig.set.highlight(second);
    CHECK(rig.set.highlighted() == rig.member('C').id);
    CHECK(log.said() == Lines{"highlighted C"});
  }
}

TEST_CASE("the selected station joins with the user's product and datum",
          "[app][compare_set]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  const mov::view::StationChoice defaults = rig.query.request().station;
  rig.query.chooseProduct(1);
  const mov::view::StationChoice with_product = rig.query.request().station;
  REQUIRE(with_product != defaults);
  rig.query.chooseDatum(0);
  REQUIRE(rig.query.request().station != with_product);
  rig.add(pensacola());
  CHECK(station_choice(rig.member('A').choice) == rig.query.request().station);

  // Later edits are the query's alone.
  const mov::view::MemberChoice joined = rig.member('A').choice;
  rig.query.chooseDatum(1);
  CHECK(rig.member('A').choice == joined);
  CHECK(station_choice(joined) != rig.query.request().station);
}

TEST_CASE("the selected site joins with the series known of it",
          "[app][compare_set]") {
  Rig rig;
  rig.selection.select(river());
  rig.query.adopt(site_id("USGS-01646500"),
                  site({{.id = 'a', .code = "00065"}}));
  rig.add(river());
  CHECK_FALSE(
      mov::view::series_pending(station_choice(rig.member('A').choice)));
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

// Decision 153: the stations of one comparison on one datum, where served.
TEST_CASE("a station joins at the datum the user picked last",
          "[app][compare_set]") {
  Rig rig;
  rig.install_coops();
  rig.selection.select(pensacola());
  const auto navd88 = [](const mov::view::MemberChoice& choice) {
    return mov::view::chosen_datum(station_choice(choice)) ==
           mov::core::coops::Datum::navd88;
  };
  const auto* const start =
      std::get_if<mov::view::CoopsChoice>(&rig.query.request().station);
  REQUIRE(start != nullptr);
  const auto row =
      std::ranges::find(start->datum_rows(), mov::core::coops::Datum::navd88,
                        &mov::view::CoopsDatumRow::datum);
  REQUIRE(row != start->datum_rows().end());
  rig.query.chooseDatum(static_cast<int>(row - start->datum_rows().begin()));
  // Another station is selected, so this one joins by its start.
  rig.selection.select(river());
  CHECK(navd88(rig.member(rig.add(pensacola())).choice));
  // One that does not serve it joins at its own.
  CHECK_FALSE(navd88(rig.member(rig.add(panama_city())).choice));
}

TEST_CASE("a station added before the query has heard that it is selected",
          "[app][compare_set]") {
  // The listener that adds is connected before the Query is made, so the
  // Query still has the station before.
  const mov::test::ManualTime time{mov::test::app::mid_november()};
  const mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  const mov::app::DisplaySetting display{settings, zones, time};
  mov::app::StationLayers layers;
  const auto catalog = mov::test::app::coops_stations();
  layers.install<Coops>(layer_of<Coops>(catalog));
  const mov::app::ProjectLayerListModel projects;
  mov::app::Selection selection;
  std::function<void()> on_selected = [] {};
  QObject::connect(&selection, &mov::app::Selection::changed, &selection,
                   [&] { on_selected(); });
  const mov::app::SavedAnswers saved;
  const mov::app::RunPairs pairs{projects, layers};
  const mov::app::Query query{
      selection,
      {.layers = layers, .pairs = pairs, .saved = saved},
      time,
      display};
  CompareSet set{query, {.catalogs = layers, .projects = projects}};

  selection.select(pensacola());
  on_selected = [&] { set.add(must(selection.station())); };
  selection.select(panama_city());
  CHECK_FALSE(set.slot_of(pensacola()).has_value());
  REQUIRE(set.slot_of(panama_city()) == slot('A'));
  CHECK(must(set.members()[0]).choice ==
        mov::view::start_member(panama_city(), catalog.get()));
}

// ---- Catalogs ----

TEST_CASE("the first catalog gives the waiting members their choice",
          "[app][compare_set]") {
  Rig rig;
  rig.add(pensacola());
  rig.add(buoy(1));
  rig.add(panama_city());
  REQUIRE(
      std::holds_alternative<mov::view::CoopsUnlisted>(rig.member('A').choice));
  const MemberId id = rig.member('A').id;
  const Log log{rig.set};

  rig.install_coops();
  CHECK(log.said() == Lines{"choiceChanged A", "choiceChanged C"});
  CHECK(std::holds_alternative<mov::view::CoopsChoice>(rig.member('A').choice));
  CHECK(rig.member('A').id == id);
}

TEST_CASE("another network's catalog changes no choice", "[app][compare_set]") {
  Rig rig;
  rig.add(pensacola());
  rig.add(buoy(1));
  const auto install_ndbc = [&rig] {
    rig.layers.install<Ndbc>(
        layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  };
  Log log{rig.set};
  SECTION("before CO-OPS has one: Pensacola still waits") {
    install_ndbc();
    CHECK(std::holds_alternative<mov::view::CoopsUnlisted>(
        rig.member('A').choice));
  }
  SECTION("after CO-OPS's") {
    rig.install_coops();
    log.clear();
    const auto before = rig.set.members();
    install_ndbc();
    CHECK(rig.set.members() == before);
  }
  CHECK(log.said().empty());
}

TEST_CASE("a member stays when a catalog offers less, or lacks it",
          "[app][compare_set]") {
  Rig rig;
  rig.install_coops();
  rig.add(pensacola());
  rig.add(panama_city());
  const mov::view::MemberChoice before = rig.member('A').choice;
  rig.layers.install<Coops>(layer_of<Coops>(pensacola_without_tides()));
  CHECK(rig.member('A').choice != before);
  CHECK(rig.set.slot_of(pensacola()) == slot('A'));
  CHECK(
      std::holds_alternative<mov::view::CoopsUnlisted>(rig.member('B').choice));
  CHECK(rig.set.slot_of(panama_city()) == slot('B'));
}

TEST_CASE("a changed choice can ask for the same", "[app][compare_set]") {
  // The new catalog offers one datum more: the menu changes, the request does
  // not, so whoever fetches compares the requests.
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(pensacola_with(
      R"({"observed": ["six_minute"], "predictions": "any_interval",
          "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})")));
  rig.add(pensacola());
  const auto request = request_of(rig, rig.member('A'));
  const Log log{rig.set};
  rig.layers.install<Coops>(layer_of<Coops>(pensacola_with(
      R"({"observed": ["six_minute"], "predictions": "any_interval",
          "datums_offered": ["MLLW", "NAVD88"],
          "datums": {"MLLW": -0.188, "NAVD88": -0.09}})")));
  CHECK(log.said() == Lines{"choiceChanged A"});
  CHECK(request_of(rig, rig.member('A')) == request);
}

// ---- Adopting a site's series ----

TEST_CASE("a member adopts its site's series", "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  rig.add(river());
  const MemberId id = rig.member('B').id;
  REQUIRE(mov::view::series_pending(station_choice(rig.member('B').choice)));
  const Log log{rig.set};

  const Member* const adopted =
      rig.set.adopt(id, site_id("USGS-01646500"),
                    site({{.id = 'a', .code = "00065"}}), rig.time.now());
  REQUIRE(adopted != nullptr);
  CHECK(*adopted == rig.member('B'));
  CHECK_FALSE(mov::view::series_pending(station_choice(adopted->choice)));
  // Its fetch called it, so nothing may lead back to that fetch.
  CHECK(log.said().empty());
}

TEST_CASE("a fetch that lands as its member joins can adopt at once",
          "[app][compare_set]") {
  Rig rig;
  bool adopted = false;
  QObject::connect(
      &rig.set, &CompareSet::added, &rig.set, [&](const Member& member) {
        adopted = rig.set.adopt(member.id, site_id("USGS-01646500"),
                                site({{.id = 'a', .code = "00065"}}),
                                rig.time.now()) != nullptr;
      });
  rig.add(river());
  CHECK(adopted);
  CHECK_FALSE(
      mov::view::series_pending(station_choice(rig.member('A').choice)));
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
        mov::view::product_menu(station_choice(member->choice)).rows;
    return std::ranges::count_if(rows, &mov::view::MenuRow::dormant);
  };
  CHECK(dormant_at(last) == 0);
  CHECK(dormant_at(last + std::chrono::days{2000}) == 1);
}

TEST_CASE("series for a member that left, or for another site, change nothing",
          "[app][compare_set]") {
  Rig rig;
  rig.add(river());
  rig.add(buoy(1));
  const auto series = [] { return site({{.id = 'a', .code = "00065"}}); };
  const auto now = rig.time.now();
  const auto before = rig.set.members();
  CHECK(rig.set.adopt(rig.member('A').id, site_id("USGS-02037500"), series(),
                      now) == nullptr);
  CHECK(rig.set.adopt(rig.member('B').id, site_id("USGS-01646500"), series(),
                      now) == nullptr);
  CHECK(rig.set.members() == before);

  // Gone and back in the same slot: the late series are the old member's.
  const MemberId old = rig.member('A').id;
  rig.set.remove(old);
  rig.add(river());
  CHECK(rig.set.adopt(old, site_id("USGS-01646500"), series(), now) == nullptr);
  CHECK(mov::view::series_pending(station_choice(rig.member('A').choice)));
}

// ---- Project layers ----

TEST_CASE("a project station joins, and leaves with its layer",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId kept = rig.add_layer("kept.imeds");
  const mov::view::LayerId gone = rig.add_layer("gone.imeds");
  rig.add(in_layer(gone));
  rig.add(buoy(1));
  rig.add(in_layer(kept));
  CHECK(std::holds_alternative<mov::view::ProjectStation>(
      rig.member('A').choice));

  rig.projects.remove(1);
  rig.set.forget_layer(gone);
  CHECK(rig.letters() == "BC");
  CHECK(rig.set.slot_of(in_layer(kept)) == slot('C'));
}

TEST_CASE("a set has a fetched member or project stations only",
          "[app][compare_set]") {
  Rig rig;
  CHECK_FALSE(rig.set.any_fetched());
  rig.add(in_layer(rig.add_layer("run.imeds")));
  CHECK_FALSE(rig.set.any_fetched());
  rig.add(buoy(1));
  CHECK(rig.set.any_fetched());
  rig.set.toggle(buoy(1));
  CHECK_FALSE(rig.set.any_fetched());
}

TEST_CASE("a station of a layer that is gone is refused",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId gone = rig.add_layer("gone.imeds");
  rig.projects.remove(0);
  const Refusals refusals{rig.set};
  rig.set.add(in_layer(gone));
  rig.set.toggle(in_layer(gone));
  CHECK(rig.letters().empty());
  const std::pair refused{in_layer(gone), AddRefused::layer_gone};
  CHECK(refusals.said == std::vector{refused, refused});
}

// ---- Signals ----

TEST_CASE("each change tells what changed", "[app][compare_set]") {
  Rig rig;
  Log log{rig.set};
  rig.add(buoy(1));
  CHECK(log.said() == Lines{"added A"});
  log.clear();
  rig.set.add(buoy(1));
  CHECK(log.said() == Lines{"addRefused"});
  log.clear();
  const MemberId id = rig.member('A').id;
  rig.set.set_shown(id, false);
  CHECK(log.said() == Lines{"shownChanged A"});
  log.clear();
  rig.set.set_shown(id, false);  // hidden already
  CHECK(log.said().empty());
  rig.set.remove(id);
  CHECK(log.said() == Lines{"removed A"});
  CHECK_FALSE(rig.set.notifying());
}

TEST_CASE("a catalog for an empty set tells nothing", "[app][compare_set]") {
  Rig rig;
  const Log log{rig.set};
  rig.install_coops();
  CHECK(log.said().empty());
}

TEST_CASE("added and removed hand over the member and its slot",
          "[app][compare_set]") {
  Rig rig;
  rig.add(buoy(1));
  std::vector<std::pair<Member, CompareSlot>> seen;
  const auto see = [&seen](const Member& member, CompareSlot at) {
    seen.emplace_back(member, at);
  };
  QObject::connect(&rig.set, &CompareSet::added, &rig.set, see);
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set, see);
  rig.add(buoy(2));
  const Member joined = rig.member('B');
  rig.set.set_shown(joined.id, false);
  const Member hidden = rig.member('B');
  rig.remove('B');
  CHECK(seen == std::vector{std::pair{joined, slot('B')},
                            std::pair{hidden, slot('B')}});
}

TEST_CASE("a change is made when its signal comes", "[app][compare_set]") {
  Rig rig;
  std::string letters;
  std::optional<bool> shown;
  QObject::connect(&rig.set, &CompareSet::added, &rig.set,
                   [&] { letters = rig.letters(); });
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set,
                   [&] { letters = rig.letters(); });
  QObject::connect(&rig.set, &CompareSet::shownChanged, &rig.set,
                   [&](MemberId id) { shown = rig.set.find(id)->shown; });
  rig.add(buoy(1));
  rig.add(buoy(2));
  CHECK(letters == "AB");
  rig.set.set_shown(rig.member('B').id, false);
  CHECK(shown == false);
  rig.remove('A');
  CHECK(letters == "B");
}

TEST_CASE("all of a removed layer's members have left when the first is told",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("gone.imeds");
  const mov::view::LayerId other = rig.add_layer("kept.imeds");
  rig.add(in_layer(layer, 0));
  rig.add(in_layer(other));
  rig.add(in_layer(layer, 1));
  Lines at_each;
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set,
                   [&](const Member&, CompareSlot left) {
                     at_each.push_back(std::format("{} left {}", left.letter(),
                                                   rig.letters()));
                   });
  rig.projects.remove(0);
  rig.set.forget_layer(layer);
  CHECK(at_each == Lines{"A left B", "C left B"});
}

TEST_CASE("every choice is the new one when the first change is told",
          "[app][compare_set]") {
  Rig rig;
  rig.add(pensacola());
  rig.add(panama_city());
  std::vector<bool> last_waits;
  QObject::connect(&rig.set, &CompareSet::choiceChanged, &rig.set, [&] {
    last_waits.push_back(std::holds_alternative<mov::view::CoopsUnlisted>(
        rig.member('B').choice));
  });
  rig.install_coops();
  CHECK(last_waits == std::vector{false, false});
}

TEST_CASE("a removed layer is told of once, after its last station",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId two = rig.add_layer("two.imeds");
  const mov::view::LayerId none = rig.add_layer("none.imeds");
  rig.add(in_layer(two, 0));
  rig.add(buoy(1));
  rig.add(in_layer(two, 1));
  Lines told;
  QObject::connect(&rig.set, &CompareSet::removed, &rig.set,
                   [&] { told.emplace_back("removed"); });
  QObject::connect(&rig.set, &CompareSet::layerForgotten, &rig.set,
                   [&](mov::view::LayerId layer, std::size_t members) {
                     CHECK(layer == two);
                     told.push_back(std::format("{} left", members));
                   });
  rig.set.forget_layer(none);
  CHECK(told.empty());
  rig.set.forget_layer(two);
  CHECK(told == Lines{"removed", "removed", "2 left"});
}

TEST_CASE("a station taken out by itself is told of after it has left",
          "[app][compare_set]") {
  Rig rig;
  const mov::view::LayerId layer = rig.add_layer("run.imeds");
  rig.add(in_layer(layer, 0));
  rig.add(buoy(1));
  rig.add(buoy(2));
  const MemberId second = rig.member('C').id;
  std::vector<StationRef> out;
  QObject::connect(&rig.set, &CompareSet::takenOut, &rig.set,
                   [&](const StationRef& station) {
                     CHECK_FALSE(rig.set.slot_of(station).has_value());
                     out.push_back(station);
                   });
  rig.set.remove(second);
  rig.set.remove(second);  // it has left
  rig.set.toggle(buoy(1));
  rig.set.forget_layer(layer);
  CHECK(out == std::vector<StationRef>{buoy(2), buoy(1)});
}
