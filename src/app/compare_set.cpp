// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_set.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/member_choice.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// The first slot whose place in `members` passes `wanted`; nullopt when none
/// does.
template <std::predicate<const std::optional<Member>&> Wanted>
[[nodiscard]] std::optional<view::CompareSlot> first_slot(
    const CompareSet::Members& members, Wanted wanted) {
  const auto found = std::ranges::find_if(members, std::move(wanted));
  // Of the end's index make gives none.
  return view::CompareSlot::make(
      static_cast<std::size_t>(std::distance(members.begin(), found)));
}

/// The slot of the first member that passes `wanted`.
template <std::predicate<const Member&> Wanted>
[[nodiscard]] std::optional<view::CompareSlot> slot_where(
    const CompareSet::Members& members, Wanted wanted) {
  return first_slot(members, [&wanted](const std::optional<Member>& member) {
    return member and wanted(*member);
  });
}

[[nodiscard]] bool is_of_layer(const Member& member, view::LayerId layer) {
  const view::StationRef station = view::station_of(member.choice);
  const auto* const project = std::get_if<view::ProjectStationRef>(&station);
  return project != nullptr and project->layer == layer;
}

/// The Query's choice when it is `station`'s; nullopt for another station.
/// Asked of the Query, not of the Selection: while a new selection is being
/// told, the Query may still hold the station before it.
[[nodiscard]] std::optional<view::MemberChoice> users_choice(
    const Query& query, const view::StationRef& station) {
  auto choice = view::as_member(query.request().station);
  return choice and view::station_of(*choice) == station ? choice
                                                         : std::nullopt;
}

}  // namespace

CompareSet::CompareSet(const Selection& selection, const Query& query,
                       StationSources sources, QObject* parent)
    : QAbstractListModel{parent},
      selection_{&selection},
      query_{&query},
      sources_{sources} {
  QObject::connect(selection_, &Selection::changed, this,
                   &CompareSet::tell_candidate);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &CompareSet::on_catalog_installed);
}

CompareSet::~CompareSet() = default;

// ---- The rows ----

int CompareSet::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : count();
}

QVariant CompareSet::data(const QModelIndex& index, int role) const {
  if (not checkIndex(index, CheckIndexOption::IndexIsValid |
                                CheckIndexOption::ParentIsInvalid)) {
    return {};
  }
  const auto slot = slot_at(index.row());
  if (not slot) {
    return {};
  }
  const std::optional<Member>& member = members_[slot->index()];
  if (not member) {
    return {};
  }
  switch (role) {
    case SlotRole:
      return static_cast<int>(slot->index());
    case LetterRole:
      return letter_of(*slot);
    case NameRole:
      return facts_of(sources_, view::station_of(member->choice)).name;
    case SourceNameRole:
      return facts_of(sources_, view::station_of(member->choice)).label;
    case ShownRole:
      return member->shown;
    default:
      return {};
  }
}

QHash<int, QByteArray> CompareSet::roleNames() const {
  return {{SlotRole, "slot"},
          {LetterRole, "letter"},
          {NameRole, "name"},
          {SourceNameRole, "sourceName"},
          {ShownRole, "shown"}};
}

int CompareSet::count() const noexcept {
  return static_cast<int>(
      std::ranges::count_if(members_, &std::optional<Member>::has_value));
}

std::optional<view::CompareSlot> CompareSet::slot_at(int row) const noexcept {
  int members_before = 0;
  for (std::size_t i = 0; i < members_.size(); ++i) {
    if (not members_[i]) {
      continue;
    }
    if (members_before == row) {
      return view::CompareSlot::make(i);
    }
    ++members_before;
  }
  return std::nullopt;
}

int CompareSet::row_of(view::CompareSlot slot) const noexcept {
  return static_cast<int>(
      std::ranges::count_if(members_ | std::views::take(slot.index()),
                            &std::optional<Member>::has_value));
}

// ---- The members ----

const Member* CompareSet::find(MemberId id) const noexcept {
  for (const std::optional<Member>& member : members_) {
    if (member and member->id == id) {
      return &*member;
    }
  }
  return nullptr;
}

std::optional<view::CompareSlot> CompareSet::slot_of(
    MemberId id) const noexcept {
  return slot_where(members_, [id](const Member& m) { return m.id == id; });
}

std::optional<view::CompareSlot> CompareSet::slot_of(
    const view::StationRef& station) const {
  return slot_where(members_, [&station](const Member& m) {
    return view::station_of(m.choice) == station;
  });
}

std::optional<view::CompareSlot> CompareSet::free_slot() const noexcept {
  return first_slot(members_,
                    [](const auto& member) { return not member.has_value(); });
}

std::expected<view::CompareSlot, AddRefused> CompareSet::add(
    const view::StationRef& station) {
  const auto refuse = [&](AddRefused why) {
    Q_EMIT addRefused(station, why);
    return std::unexpected{why};
  };
  if (slot_of(station)) {
    return refuse(AddRefused::already_member);
  }
  const auto slot = free_slot();
  if (not slot) {
    return refuse(AddRefused::full);
  }
  const MemberId id{next_id_++};
  auto choice = users_choice(*query_, station);
  const int row = row_of(*slot);
  beginInsertRows({}, row, row);
  members_[slot->index()] =
      Member{.id = id,
             .choice = choice ? *std::move(choice)
                              : start_member(sources_.catalogs, station)};
  endInsertRows();
  Q_EMIT countChanged();
  Q_EMIT added(id);
  tell_candidate();
  return *slot;
}

void CompareSet::toggle(const view::StationRef& station) {
  if (const auto slot = slot_of(station)) {
    leave(*slot);
  } else {
    std::ignore = add(station);  // addRefused tells of a refusal
  }
}

void CompareSet::addCandidate() {
  if (const auto offered = candidate()) {
    std::ignore = add(offered->station);  // as in toggle
  }
}

void CompareSet::remove(int row) {
  if (const auto slot = slot_at(row)) {
    leave(*slot);
  }
}

void CompareSet::leave(view::CompareSlot slot) {
  std::optional<Member>& held = members_[slot.index()];
  const int row = row_of(slot);
  beginRemoveRows({}, row, row);
  const std::optional<Member> left = std::exchange(held, std::nullopt);
  endRemoveRows();
  Q_EMIT countChanged();
  if (left) {
    Q_EMIT removed(*left);
  }
  tell_candidate();
}

void CompareSet::setShown(int row, bool shown) {
  const auto slot = slot_at(row);
  if (not slot) {
    return;
  }
  std::optional<Member>& member = members_[slot->index()];
  if (not member or member->shown == shown) {
    return;
  }
  member->shown = shown;
  const MemberId id = member->id;
  const QModelIndex changed = index(row);
  Q_EMIT dataChanged(changed, changed, {ShownRole});
  Q_EMIT shownChanged(id);
}

void CompareSet::forget_layer(view::LayerId layer) {
  // Looked for again after each: a slot of its signals may change the set.
  while (const auto slot = slot_where(members_, [layer](const Member& m) {
           return is_of_layer(m, layer);
         })) {
    leave(*slot);
  }
}

const Member* CompareSet::adopt(
    MemberId id, const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries site, core::Time now) {
  const auto slot = slot_of(id);
  if (not slot) {
    return nullptr;
  }
  std::optional<Member>& member = members_[slot->index()];
  if (not member) {
    return nullptr;
  }
  auto choice = view::adopt_member(member->choice, station, std::move(site),
                                   std::chrono::floor<std::chrono::days>(now));
  if (not choice) {
    return nullptr;
  }
  member->choice = *std::move(choice);
  return &*member;
}

void CompareSet::on_catalog_installed() {
  std::vector<MemberId> changed;
  for (std::optional<Member>& member : members_) {
    if (not member) {
      continue;
    }
    auto choice = relist_member(sources_.catalogs, member->choice);
    if (choice != member->choice) {
      member->choice = std::move(choice);
      changed.push_back(member->id);
    }
  }
  if (const int rows = count(); rows > 0) {
    Q_EMIT dataChanged(index(0), index(rows - 1), {NameRole});
  }
  for (const MemberId id : changed) {
    if (find(id) != nullptr) {  // a slot may have removed it
      Q_EMIT choiceChanged(id);
    }
  }
  tell_candidate();
}

// ---- The panel's mode ----

void CompareSet::setComparing(bool comparing) {
  if (comparing_ == comparing) {
    return;
  }
  comparing_ = comparing;
  Q_EMIT comparingChanged();
  Q_EMIT candidateChanged();
}

void CompareSet::tell_candidate() {
  if (comparing_) {
    Q_EMIT candidateChanged();
  }
}

std::optional<Candidate> CompareSet::candidate() const {
  const std::optional<view::StationRef>& selected = selection_->current();
  if (not comparing_ or not selected or slot_of(*selected)) {
    return std::nullopt;
  }
  return Candidate{.station = *selected, .slot = free_slot()};
}

bool CompareSet::hasCandidate() const { return candidate().has_value(); }

QString CompareSet::candidateName() const {
  const auto offered = candidate();
  return offered ? facts_of(sources_, offered->station).name : QString{};
}

QString CompareSet::candidateLetter() const {
  const auto offered = candidate();
  return offered and offered->slot ? letter_of(*offered->slot) : QString{};
}

}  // namespace mov::app
