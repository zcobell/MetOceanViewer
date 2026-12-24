// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <array>
#include <compare>
#include <cstdint>
#include <expected>
#include <optional>

#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// One stay of a station in the compare set. Only a CompareSet makes one, and
/// it never makes the same one twice: a station that leaves and comes back,
/// into the same slot even, is another member. So a result that arrives late
/// is matched by its MemberId, never by its slot or station.
class MemberId {
 public:
  friend constexpr auto operator<=>(MemberId, MemberId) = default;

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
  /// Whether the user shows its row. It is the member's, not its line's: a
  /// member can be hidden while it loads or sits out, and stays hidden when
  /// its series land.
  bool shown = true;
  friend bool operator==(const Member&, const Member&) = default;
};

/// Why CompareSet::add added nothing.
enum class AddRefused : std::uint8_t {
  full,            ///< every slot is taken
  already_member,  ///< the station is in the set
};

/// The selected station while the panel is in Compare mode and the station is
/// not a member: the row that offers to add it.
struct Candidate {
  view::StationRef station;
  /// The slot it would take; nullopt when the set is full.
  std::optional<view::CompareSlot> slot;
  friend bool operator==(const Candidate&, const Candidate&) = default;
};

/// The compare set (docs/chart-design.md §6.3, decision 88): up to six
/// stations, each in a slot A to F that it keeps until it leaves, and whether
/// the Details card shows them (Compare mode) or the selected station. It
/// lives for the run. It fetches nothing.
///
/// As a list model it has a row per member, in slot order. A row is not a
/// slot: with A and C taken, C's row is 1. QML names members by row, checked
/// here; a row that is not there changes nothing.
///
/// - A member's choice is the one it had when it was added: the Query's for
///   the selected station (the user's product and datum), else its network's
///   defaults. Later edits of the Query do not reach it. Only a newly
///   installed catalog (choiceChanged) and adopt() change it.
/// - A member whose station leaves its catalog stays, as the selection does.
///   One of a removed project layer leaves with it (forget_layer).
///
/// Signals, in this order; every change is made before the first of them,
/// but for the model's own rowsAboutToBe…:
///
/// | Change | Signals |
/// |---|---|
/// | a station joins | rowsInserted, countChanged, added, candidateChanged |
/// | a member leaves | rowsRemoved, countChanged, removed, candidateChanged |
/// | an add is refused | addRefused |
/// | a row is shown or hidden | dataChanged, shownChanged |
/// | a catalog is installed | dataChanged (the names), choiceChanged for each
/// member whose choice it changed, candidateChanged | | adopt() | none | | the
/// mode | comparingChanged, candidateChanged | | the selection |
/// candidateChanged |
///
/// candidateChanged comes only in Compare mode, or as it ends, and means that
/// candidate() may have changed. adopt() is silent because the member's fetch
/// calls it: a signal would lead back to that fetch.
///
/// A slot may change the set in turn, except from the model's own signals and
/// countChanged. Slots connected after it then hear of the inner change
/// first, so whoever is given a MemberId looks it up: find() is null for a
/// member that has left.
///
/// GUI thread. Registered for QML by ui as the uncreatable type `CompareSet`.
/// Not final: QML's registration derives from it.
class CompareSet : public QAbstractListModel {
  Q_OBJECT
  /// The number of members, and the most there can be ("3 of 6 stations").
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
  Q_PROPERTY(int capacity READ capacity CONSTANT FINAL)
  /// Compare mode: the Details card shows the set, not the selected station.
  Q_PROPERTY(bool comparing READ comparing WRITE setComparing NOTIFY
                 comparingChanged FINAL)
  /// The candidate row: whether there is one, its station's name, and the
  /// letter it would take, empty when the set is full (Add is off).
  Q_PROPERTY(bool hasCandidate READ hasCandidate NOTIFY candidateChanged FINAL)
  Q_PROPERTY(
      QString candidateName READ candidateName NOTIFY candidateChanged FINAL)
  Q_PROPERTY(QString candidateLetter READ candidateLetter NOTIFY
                 candidateChanged FINAL)

 public:
  enum Role : int {
    /// The slot's index: its color's in Tokens.compareSlots.
    SlotRole = Qt::UserRole + 1,
    /// "A" to "F".
    LetterRole,
    /// The station's name; its id when it has none.
    NameRole,
    /// Where it comes from: "NOAA CO-OPS", or a project layer's file.
    SourceNameRole,
    ShownRole,
  };
  Q_ENUM(Role)

  /// The members by CompareSlot::index, as in view::CompareSnapshot.
  using Members = std::array<std::optional<Member>, view::CompareSlot::count>;

  /// Each reference must outlive the object.
  CompareSet(const Selection& selection, const Query& query,
             StationSources sources, QObject* parent = nullptr);
  CompareSet(const CompareSet&) = delete;
  CompareSet& operator=(const CompareSet&) = delete;
  CompareSet(CompareSet&&) = delete;
  CompareSet& operator=(CompareSet&&) = delete;
  ~CompareSet() override;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  // ---- The members ----

  [[nodiscard]] const Members& members() const noexcept { return members_; }
  /// The member `id`, or null once it has left. Good until the set changes.
  [[nodiscard]] const Member* find(MemberId id) const noexcept;
  /// The slot of the member `id`, or of the member that `station` is.
  [[nodiscard]] std::optional<view::CompareSlot> slot_of(
      MemberId id) const noexcept;
  [[nodiscard]] std::optional<view::CompareSlot> slot_of(
      const view::StationRef& station) const;

  /// Adds `station`, shown, in the lowest free slot, which it returns. A
  /// station that is a member already is refused as that, also when the set is
  /// full.
  [[nodiscard]] std::expected<view::CompareSlot, AddRefused> add(
      const view::StationRef& station);
  /// Shift-click: adds `station`, or removes it when it is a member.
  void toggle(const view::StationRef& station);
  /// Adds the candidate; nothing without one.
  Q_INVOKABLE void addCandidate();
  Q_INVOKABLE void remove(int row);
  Q_INVOKABLE void setShown(int row, bool shown);
  /// Project layer `layer` was removed: its stations leave
  /// (ProjectLayerListModel::removed).
  void forget_layer(view::LayerId layer);

  /// Gives member `id` the series of its site `station`, which its fetch has
  /// asked for first (view::SeriesFirst). `now` is the instant the fetch read
  /// for its sink: the menu tells by its day which series are recent. The
  /// member with its menu, for the request to make of it; null, and nothing
  /// changed, when it has left or is not that site.
  [[nodiscard]] const Member* adopt(
      MemberId id, const core::StationId<core::provider::Usgs>& station,
      core::usgs::SiteSeries site, core::Time now);

  // ---- The panel's mode ----

  [[nodiscard]] bool comparing() const noexcept { return comparing_; }
  void setComparing(bool comparing);
  /// Worked out when asked, so it is never behind the selection or the set.
  [[nodiscard]] std::optional<Candidate> candidate() const;

  [[nodiscard]] int count() const noexcept;
  [[nodiscard]] static constexpr int capacity() noexcept {
    return static_cast<int>(view::CompareSlot::count);
  }
  [[nodiscard]] bool hasCandidate() const;
  [[nodiscard]] QString candidateName() const;
  [[nodiscard]] QString candidateLetter() const;

 Q_SIGNALS:
  void countChanged();
  void added(mov::app::MemberId id);
  /// `member` as it was when it left.
  void removed(const mov::app::Member& member);
  /// add() or toggle() changed nothing.
  void addRefused(const mov::view::StationRef& station,
                  mov::app::AddRefused why);
  void shownChanged(mov::app::MemberId id);
  /// A catalog changed what is asked of the member.
  void choiceChanged(mov::app::MemberId id);
  void comparingChanged();
  void candidateChanged();

 private:
  void on_catalog_installed();
  /// Empties `slot`, which must be taken.
  void leave(view::CompareSlot slot);
  /// candidateChanged in Compare mode; outside it there is none to change.
  void tell_candidate();
  [[nodiscard]] std::optional<view::CompareSlot> free_slot() const noexcept;
  /// The slot of the member in `row`; nullopt for a row that is not there.
  [[nodiscard]] std::optional<view::CompareSlot> slot_at(
      int row) const noexcept;
  /// How many members come before `slot`: the row of the member there, or of
  /// one that joins there.
  [[nodiscard]] int row_of(view::CompareSlot slot) const noexcept;

  const Selection* selection_;
  const Query* query_;
  StationSources sources_;
  Members members_;
  std::uint64_t next_id_ = 1;
  bool comparing_ = false;
};

}  // namespace mov::app
