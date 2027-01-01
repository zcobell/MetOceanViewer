// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_set.hpp"

#include <QObject>
#include <QtCore/QtLogging>
#include <algorithm>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/choice_catalog.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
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

namespace {

/// The first slot whose place in `members` passes `wanted`; nullopt when none
/// does.
template <std::predicate<const std::optional<Member>&> Wanted>
[[nodiscard]] std::optional<view::CompareSlot> first_slot(
    const CompareSet::Members& members, Wanted wanted) {
  // make() has no slot for the end.
  return view::CompareSlot::make(static_cast<std::size_t>(
      std::distance(members.begin(), std::ranges::find_if(members, wanted))));
}

/// The member `id` among `members` (const or not); null when it has left.
template <class Members>
[[nodiscard]] auto member_of(Members& members, MemberId id) noexcept
    -> decltype(&*members.front()) {
  const auto found = std::ranges::find_if(members, [id](const auto& member) {
    return member and member->id == id;
  });
  return found != members.end() and *found ? &**found : nullptr;
}

[[nodiscard]] bool is_taken(const std::optional<Member>& place) {
  return place.has_value();
}

[[nodiscard]] bool is_station(const Member& member,
                              const view::StationRef& station) {
  return view::station_of(member.choice) == station;
}

/// Whether `station` is a project station that no layer holds. A catalog
/// station is always one to ask about: its id names it without its catalog.
[[nodiscard]] bool layer_is_gone(const ProjectLayerListModel& projects,
                                 const view::StationRef& station) {
  const auto* const project = std::get_if<view::ProjectStationRef>(&station);
  return project != nullptr and projects.station(*project) == nullptr;
}

}  // namespace

bool is_of_layer(const view::MemberChoice& member, view::LayerId layer) {
  const view::StationRef station = view::station_of(member);
  const auto* const project = std::get_if<view::ProjectStationRef>(&station);
  return project != nullptr and project->layer == layer;
}

KeptMember relisted(const KeptMember& was, const io::CoopsCatalog* catalog,
                    const std::optional<core::coops::Datum>& picked) {
  if (catalog == nullptr) {
    return was;
  }
  const auto listed = view::relist_member(was.choice, *catalog, picked);
  return {.choice = listed.choice,
          .shown = was.shown,
          .gone = listed.gone ? listed.gone : was.gone};
}

CompareSet::CompareSet(const Query& query, StationSources sources,
                       QObject* parent)
    : QObject{parent}, query_{&query}, sources_{sources} {
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &CompareSet::on_catalog_installed);
}

CompareSet::~CompareSet() = default;

void CompareSet::require_not_notifying() const {
  if (notifying()) {
    qFatal(
        "CompareSet: a listener of the set's signals added or removed a "
        "member");
  }
}

template <class Emit>
void CompareSet::notify(Emit emit) {
  ++notifying_;
  emit();
  --notifying_;
}

const Member* CompareSet::find(MemberId id) const noexcept {
  return member_of(members_, id);
}

std::optional<view::CompareSlot> CompareSet::slot_of(
    MemberId id) const noexcept {
  return first_slot(members_, [id](const std::optional<Member>& member) {
    return member and member->id == id;
  });
}

std::optional<view::CompareSlot> CompareSet::slot_of(
    const view::StationRef& station) const {
  return first_slot(members_, [&station](const std::optional<Member>& member) {
    return member and is_station(*member, station);
  });
}

bool CompareSet::any_fetched() const {
  return std::ranges::any_of(members_, [](const auto& member) {
    return member and view::is_fetched(member->choice);
  });
}

std::expected<view::CompareSlot, AddRefused> CompareSet::place_for(
    const view::StationRef& station) const {
  if (layer_is_gone(sources_.projects, station)) {
    return std::unexpected{AddRefused::layer_gone};
  }
  if (slot_of(station)) {
    return std::unexpected{AddRefused::already_member};
  }
  const auto free = first_slot(
      members_, [](const auto& member) { return not member.has_value(); });
  if (not free) {
    return std::unexpected{AddRefused::full};
  }
  return *free;
}

view::Relisted<view::MemberChoice> CompareSet::choice_for(
    const view::StationRef& station) const {
  // Asked of the Query, not of the Selection: while a new selection is being
  // told, the Query may still hold the station before it.
  auto users = view::as_member(query_->request().station);
  if (users and view::station_of(*users) == station) {
    return {.choice = *std::move(users), .gone = std::nullopt};
  }
  return query_->saved_choice_of(station).value_or(
      view::Relisted<view::MemberChoice>{
          .choice =
              view::start_member(station, choice_catalog(sources_.catalogs),
                                 query_->picked_datum()),
          .gone = std::nullopt});
}

void CompareSet::add(const view::StationRef& station) {
  require_not_notifying();
  const auto place = place_for(station);
  if (not place) {
    notify([&] { Q_EMIT addRefused(station, place.error()); });
    return;
  }
  view::Relisted<view::MemberChoice> made = choice_for(station);
  const Member& member =
      members_[place->index()].emplace(Member{.id = MemberId{next_id_++},
                                              .choice = std::move(made.choice),
                                              .gone = made.gone});
  notify([&] { Q_EMIT added(member, *place); });
  notify([&] { Q_EMIT letIn(station, *place); });
}

void CompareSet::toggle(const view::StationRef& station) {
  if (slot_of(station)) {
    take_out([&station](const Member& member) {
      return is_station(member, station);
    });
    notify([&] { Q_EMIT takenOut(station); });
  } else {
    add(station);
  }
}

void CompareSet::remove(MemberId id) {
  if (const Member* const member = find(id)) {
    toggle(view::station_of(member->choice));
  }
}

KeptMembers CompareSet::clear() {
  KeptMembers kept;
  std::ranges::transform(
      members_, kept.begin(), [](const std::optional<Member>& member) {
        return member.transform([](const Member& m) {
          return KeptMember{
              .choice = m.choice, .shown = m.shown, .gone = m.gone};
        });
      });
  const std::size_t left = take_out([](const Member&) { return true; });
  if (left > 0) {
    notify([&] { Q_EMIT cleared(left); });
  }
  return kept;
}

void CompareSet::put_back(const KeptMembers& kept) {
  require_not_notifying();
  if (std::ranges::any_of(members_, &is_taken)) {
    return;
  }
  const io::CoopsCatalog* const catalog = choice_catalog(sources_.catalogs);
  const auto member_again =
      [this, catalog](const KeptMember& was) -> std::optional<Member> {
    if (layer_is_gone(sources_.projects, view::station_of(was.choice))) {
      return std::nullopt;
    }
    const auto listed = relisted(was, catalog, query_->picked_datum());
    return Member{.id = MemberId{next_id_++},
                  .choice = listed.choice,
                  .shown = listed.shown,
                  .gone = listed.gone};
  };
  std::ranges::transform(kept, members_.begin(),
                         [&member_again](const std::optional<KeptMember>& was) {
                           return was.and_then(member_again);
                         });
  for (const view::CompareSlot slot : view::CompareSlot::all) {
    if (const std::optional<Member>& member = members_[slot.index()]) {
      notify([&] { Q_EMIT added(*member, slot); });
    }
  }
  const auto back =
      static_cast<std::size_t>(std::ranges::count_if(members_, &is_taken));
  if (back > 0) {
    notify([&] { Q_EMIT restored(back); });
  }
}

void CompareSet::forget_layer(view::LayerId layer) {
  const std::size_t left = take_out([layer](const Member& member) {
    return is_of_layer(member.choice, layer);
  });
  if (left > 0) {
    notify([&] { Q_EMIT layerForgotten(layer, left); });
  }
}

void CompareSet::forget_layers() {
  static_cast<void>(take_out([](const Member& member) {
    return std::holds_alternative<view::ProjectStationRef>(
        view::station_of(member.choice));
  }));
}

template <class Leaves>
std::size_t CompareSet::take_out(Leaves leaves) {
  require_not_notifying();
  // A loop: it takes each out of its place as it goes.
  std::vector<std::pair<Member, view::CompareSlot>> left;
  for (auto&& [slot, member] :
       std::views::zip(view::CompareSlot::all, members_)) {
    if (member and leaves(*member)) {
      left.emplace_back(*std::move(member), slot);
      member.reset();
    }
  }
  if (highlighted_ and find(*highlighted_) == nullptr) {
    highlighted_.reset();
    notify([&] { Q_EMIT highlightedChanged(); });
  }
  for (const auto& gone : left) {
    notify([&] { Q_EMIT removed(gone.first, gone.second); });
  }
  return left.size();
}

void CompareSet::set_shown(MemberId id, bool shown) {
  Member* const member = member_of(members_, id);
  if (member == nullptr or member->shown == shown) {
    return;
  }
  member->shown = shown;
  notify([&] { Q_EMIT shownChanged(id); });
}

void CompareSet::highlight(std::optional<MemberId> id) {
  if (id == highlighted_ or (id and find(*id) == nullptr)) {
    return;
  }
  highlighted_ = id;
  notify([&] { Q_EMIT highlightedChanged(); });
}

const Member* CompareSet::adopt(
    MemberId id, const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries site, core::Time now) {
  Member* const member = member_of(members_, id);
  if (member == nullptr) {
    return nullptr;
  }
  auto choice = view::adopt_member(member->choice, station, std::move(site),
                                   std::chrono::floor<std::chrono::days>(now));
  if (not choice) {
    return nullptr;
  }
  member->choice = *std::move(choice);
  return member;
}

void CompareSet::on_catalog_installed() {
  const io::CoopsCatalog* const catalog = choice_catalog(sources_.catalogs);
  if (catalog == nullptr) {
    return;  // none to choose from yet
  }
  std::vector<MemberId> changed;
  for (std::optional<Member>& member : members_) {
    if (not member) {
      continue;
    }
    auto listed =
        view::relist_member(member->choice, *catalog, query_->picked_datum());
    if (listed.choice != member->choice) {
      member->choice = std::move(listed.choice);
      member->gone = listed.gone ? listed.gone : member->gone;
      changed.push_back(member->id);
    }
  }
  for (const MemberId id : changed) {
    notify([&] { Q_EMIT choiceChanged(id); });
  }
}

}  // namespace mov::app
