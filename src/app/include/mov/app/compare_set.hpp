// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>

#include "mov/app/query.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// One stay of a station in the compare set. Only a CompareSet makes one, and
/// it never makes the same one twice: a station that leaves and comes back,
/// into the same slot even, is another member.
///
/// It identifies the stay, not the request: the member's choice can change
/// during the stay (CompareSet::choiceChanged). So a late result is the
/// member's only when its MemberId and its fetch's generation, or its request,
/// both match.
class MemberId {
 public:
  friend constexpr auto operator<=>(MemberId, MemberId) = default;
  /// To name it in a message.
  [[nodiscard]] constexpr std::uint64_t value() const noexcept {
    return value_;
  }

 private:
  friend class CompareSet;
  explicit constexpr MemberId(std::uint64_t value) noexcept : value_{value} {}

  std::uint64_t value_;
};

/// A station of the compare set.
struct Member {
  MemberId id;
  /// What is asked of it; its station is view::station_of(choice).
  view::MemberChoice choice;
  /// Whether the user shows its line. It is the member's all the same: a
  /// member can be hidden while it loads or sits out, and stays hidden when
  /// its series land.
  bool shown = true;
  /// What it was to be asked, by a session or before another catalog came, and
  /// is not, as its station no longer offers it.
  std::optional<view::NoLongerOffered> gone = std::nullopt;
  friend bool operator==(const Member&, const Member&) = default;
};

/// A member that was taken out, without its stay: its station comes back as it
/// was, and as another member (CompareSet::put_back).
struct KeptMember {
  /// Member::choice.
  view::MemberChoice choice;
  /// Member::shown.
  bool shown;
  /// Member::gone.
  std::optional<view::NoLongerOffered> gone = std::nullopt;
  friend bool operator==(const KeptMember&, const KeptMember&) = default;
};
/// What CompareSet::clear took out, by the CompareSlot::index that each had.
using KeptMembers =
    std::array<std::optional<KeptMember>, view::CompareSlot::count>;

/// `was` as it is under the CO-OPS `catalog`, null for none, for a user who
/// picked the datum `picked` last (view::relist_member).
[[nodiscard]] KeptMember relisted(
    const KeptMember& was, const io::CoopsCatalog* catalog,
    const std::optional<core::coops::Datum>& picked = std::nullopt);

/// Whether the member's station is one of project layer `layer`.
[[nodiscard]] bool is_of_layer(const view::MemberChoice& member,
                               view::LayerId layer);

/// Why CompareSet::add added nothing.
enum class AddRefused : std::uint8_t {
  layer_gone,      ///< a project station whose layer was removed
  already_member,  ///< the station is in the set
  full,            ///< every slot is taken
};

/// The compare set (docs/chart-design.md §6.3, decision 88): up to six
/// stations, each in a slot A to F that it keeps until it leaves. It lives
/// for the run. It fetches nothing and knows of no panel: ComparePanel shows
/// it.
///
/// - A member's choice is the one it had when it was added: the Query's for
///   the selected station (the user's product and datum), else the open
///   session's of it (Query::saved_choice_of), else its network's defaults.
///   Later edits of the Query do not reach it. Only a newly installed catalog
///   (choiceChanged) and adopt() change it.
/// - A member whose station leaves its catalog stays, as the selection does.
///   One of a removed project layer leaves with it (forget_layer).
///
/// **State before signals.** Every change is made before the first signal of
/// it: when a layer goes, all its members have left when the first `removed`
/// comes, and so it is for clear(); put_back() has them all in when the first
/// `added` comes; when a catalog lands, every choice is the new one when the
/// first `choiceChanged` comes. A highlighted member that leaves is not
/// highlighted any more when its `removed` comes; `highlightedChanged` comes
/// before it.
///
/// **No listener of the set's signals adds or removes a member** (qFatal), so
/// each signal is still true when the last listener hears it. adopt(),
/// set_shown() and highlight() are allowed there. CompareData starts nothing
/// until the set has finished telling, so its own listeners may add and remove.
///
/// GUI thread.
class CompareSet : public QObject {
  Q_OBJECT

 public:
  /// The members by CompareSlot::index, as in view::CompareSnapshot.
  using Members = std::array<std::optional<Member>, view::CompareSlot::count>;

  /// Each reference must outlive the object.
  CompareSet(const Query& query, StationSources sources,
             QObject* parent = nullptr);
  CompareSet(const CompareSet&) = delete;
  CompareSet& operator=(const CompareSet&) = delete;
  CompareSet(CompareSet&&) = delete;
  CompareSet& operator=(CompareSet&&) = delete;
  ~CompareSet() override;

  [[nodiscard]] const Members& members() const noexcept { return members_; }
  /// The member `id`, or null once it has left. Good until the set changes.
  [[nodiscard]] const Member* find(MemberId id) const noexcept;
  /// The slot of the member `id`, or of the member that `station` is.
  [[nodiscard]] std::optional<view::CompareSlot> slot_of(
      MemberId id) const noexcept;
  [[nodiscard]] std::optional<view::CompareSlot> slot_of(
      const view::StationRef& station) const;
  /// Whether the set has a member whose data are asked of a network
  /// (view::is_fetched). Without one the set's range is no member's: the set is
  /// empty, or has project stations only.
  [[nodiscard]] bool any_fetched() const;
  /// What add() would do with `station` now: the slot it would take, the
  /// lowest free one, or why it would be refused. A station that is a member
  /// already is refused for that reason, also when the set is full.
  [[nodiscard]] std::expected<view::CompareSlot, AddRefused> place_for(
      const view::StationRef& station) const;

  /// A station that joins is asked for as it stands beside `run`, which the
  /// set is compared with, shown on the map or hidden; nullopt: beside the
  /// shown runs.
  void lead_by(std::optional<view::LayerId> run) noexcept { run_ = run; }

  /// Adds `station`, shown, in the slot place_for() names, and emits `added`;
  /// or changes nothing and emits `addRefused`.
  void add(const view::StationRef& station);
  /// Adds `station`, or removes it when it is a member.
  void toggle(const view::StationRef& station);
  /// Removes member `id`; nothing once it has left.
  void remove(MemberId id);
  /// Takes every member out, and returns what they were.
  [[nodiscard]] KeptMembers clear();
  /// Puts `kept` back into their slots, each as a new member with the choice
  /// and the line, shown or hidden, that it had, but for a project station
  /// whose layer was removed meanwhile. A choice without its menus
  /// (view::from_saved) gets them from the catalog, if that is installed. Only
  /// into an empty set: else nothing, since a slot may be another's.
  void put_back(const KeptMembers& kept);
  /// Project layer `layer` was removed: its stations leave
  /// (ProjectLayerListModel::removed).
  void forget_layer(view::LayerId layer);
  /// All of them are others (ProjectLayerListModel::replaced): every project
  /// station leaves. No layerForgotten(), which is told of one layer.
  void forget_layers();
  /// Shows or hides member `id`; nothing once it has left.
  void set_shown(MemberId id, bool shown);

  /// The member singled out in the list, on the map and in the chart; nullopt
  /// for none. Always a member: when it leaves, none is.
  [[nodiscard]] std::optional<MemberId> highlighted() const noexcept {
    return highlighted_;
  }
  /// Highlights member `id` in place of any other, or none for nullopt;
  /// nothing once it has left.
  void highlight(std::optional<MemberId> id);

  /// Gives member `id` the series of its site `station`, which its fetch has
  /// asked for first (view::SeriesFirst). `now` is the instant the fetch read
  /// for its sink: its day decides which series the menu calls recent. Returns
  /// the member with its menu, for the request to make of it; null, with
  /// nothing changed, when it has left or is not that site. Emits nothing: its
  /// fetch calls it, and a signal would lead back to that fetch.
  ///
  /// For USGS, the one network that is asked in two stages; another one would
  /// need its own.
  [[nodiscard]] const Member* adopt(
      MemberId id, const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries site, core::Time now);

  /// Whether one of this object's signals is running: no member may be added
  /// or removed now.
  [[nodiscard]] bool notifying() const noexcept { return notifying_ > 0; }

 Q_SIGNALS:
  /// `member` joined, in `slot`.
  void added(const mov::app::Member& member, mov::view::CompareSlot slot);
  /// `member`, as it was, left `slot`. A removed layer's station has no name
  /// any more (facts_of), so what is said of a layer names the layer, once.
  void removed(const mov::app::Member& member, mov::view::CompareSlot slot);
  /// Project layer `layer` was removed, and `members` of its stations with it,
  /// at least one: after the last `removed` of them.
  void layerForgotten(mov::view::LayerId layer, std::size_t members);
  /// add() or toggle() let `station` in, in `slot`: after its `added`. Those
  /// that put_back() brings are told by restored.
  void letIn(const mov::view::StationRef& station, mov::view::CompareSlot slot);
  /// remove() or toggle() took `station` out: after its `removed`. A removed
  /// layer's stations are told by layerForgotten, all of the set's by cleared.
  void takenOut(const mov::view::StationRef& station);
  /// clear() took out all `members`, at least one: after the last `removed`.
  void cleared(std::size_t members);
  /// put_back() brought `members` back, at least one: after the last `added`.
  void restored(std::size_t members);
  /// `station` was not added.
  void addRefused(const mov::view::StationRef& station,
                  mov::app::AddRefused why);
  void shownChanged(mov::app::MemberId id);
  /// highlighted() is another member, or none.
  void highlightedChanged();
  /// A new catalog changed the member's choice, its menus included. What is
  /// asked may be the same (a datum more in the menu): compare
  /// view::edited_request at the instant of the request that was sent, as
  /// SelectionFetch does, before fetching again.
  void choiceChanged(mov::app::MemberId id);

 private:
  void on_catalog_installed();
  /// Ends the process inside one of the set's signals (the class comment).
  void require_not_notifying() const;
  /// Runs `emit`, which emits one signal, counted in notifying_.
  template <class Emit>
  void notify(Emit emit);
  /// Takes out every member that `leaves`, then tells of each. How many they
  /// were.
  template <class Leaves>
  std::size_t take_out(Leaves leaves);
  /// What `station` joins with.
  [[nodiscard]] view::Relisted<view::MemberChoice> choice_for(
      const view::StationRef& station) const;

  const Query* query_;
  StationSources sources_;
  Members members_;
  std::optional<MemberId> highlighted_;
  std::optional<view::LayerId> run_;
  std::uint64_t next_id_ = 1;
  /// The set's signals running (nested ones count each).
  std::uint32_t notifying_ = 0;
};

}  // namespace mov::app
