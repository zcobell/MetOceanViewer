// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_announcer.hpp"

#include <QObject>
#include <QString>
#include <cstddef>
#include <utility>
#include <variant>

#include "mov/app/chart_content.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_words.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

constexpr ActionId compare_action{0};
/// Its toasts replace one another, so one generation is enough.
constexpr RequestGeneration only_generation{0};

}  // namespace

CompareAnnouncer::CompareAnnouncer(CompareAnnouncerServices services,
                                   QObject* parent)
    : ToastSource{parent}, services_{services} {
  QObject::connect(&services_.set, &CompareSet::added, this,
                   &CompareAnnouncer::on_added);
  QObject::connect(
      &services_.set, &CompareSet::removed, this,
      [this](const Member& member) { under_way_.erase(member.id); });
  QObject::connect(&services_.set, &CompareSet::addRefused, this,
                   &CompareAnnouncer::on_refused);
  QObject::connect(&services_.set, &CompareSet::layerForgotten, this,
                   &CompareAnnouncer::on_layer_forgotten);
  QObject::connect(&services_.fetch, &CompareFetch::stateChanged, this,
                   &CompareAnnouncer::on_state_changed);
  QObject::connect(&services_.panel, &ComparePanel::comparingChanged, this,
                   [this] {
                     if (services_.panel.comparing()) {
                       withdraw(only_generation);
                     }
                   });
}

CompareAnnouncer::~CompareAnnouncer() = default;

QString CompareAnnouncer::name_of(const view::StationRef& station) const {
  return facts_of(services_.stations, station).name;
}

void CompareAnnouncer::post(Message message) {
  std::vector<ToastAction> actions;
  if (not services_.panel.comparing()) {
    actions.push_back(
        {.label = QStringLiteral("Compare"), .id = compare_action});
  }
  Toast toast{.kind = Toast::Kind::info,
              .message = std::move(message),
              .origin = ToastOrigin{.source = this,
                                    .generation = only_generation,
                                    .actions = std::move(actions)}};
  if (not services_.toasts.update(toast)) {
    services_.toasts.post(std::move(toast));
  }
}

void CompareAnnouncer::act(ActionId id, RequestGeneration /*generation*/) {
  if (id == compare_action) {
    services_.panel.setComparing(true);
  }
}

void CompareAnnouncer::on_added(const Member& member, view::CompareSlot slot) {
  under_way_.insert(member.id);
  const view::StationRef station = view::station_of(member.choice);
  if (const auto* const project =
          std::get_if<view::ProjectStationRef>(&station)) {
    layers_.insert_or_assign(project->layer,
                             facts_of(services_.stations, station).label);
  }
  const QString said = compare_words::added(name_of(station), letter_of(slot));
  if (services_.panel.comparing()) {
    services_.panel.announce(said);
  } else {
    post({.title = said, .body = {}, .details = {}});
  }
}

void CompareAnnouncer::on_refused(const view::StationRef& station,
                                  AddRefused why) {
  switch (why) {
    case AddRefused::full:
      post({.title = compare_words::full(),
            .body =
                QStringLiteral("Remove one to add %1.").arg(name_of(station)),
            .details = {}});
      return;
    case AddRefused::already_member: {
      const auto slot = services_.set.slot_of(station);
      post({.title = compare_words::already_in(
                name_of(station), slot ? letter_of(*slot) : QString{}),
            .body = {},
            .details = {}});
      return;
    }
    case AddRefused::layer_gone:
      return;  // nothing that is shown can be asked for then
  }
}

void CompareAnnouncer::on_layer_forgotten(view::LayerId layer,
                                          std::size_t members) {
  const auto found = layers_.find(layer);
  const QString name = found != layers_.end() ? found->second : QString{};
  if (found != layers_.end()) {
    layers_.erase(found);
  }
  post({.title = compare_words::layer_left(name, members),
        .body = {},
        .details = {}});
}

void CompareAnnouncer::on_state_changed(MemberId id) {
  const MemberState* const state = services_.fetch.state(id);
  if (state == nullptr) {
    return;  // a listener before this one took it out
  }
  if (can_cancel(*state)) {
    under_way_.insert(id);
    return;
  }
  // Other units change the state of one that has its data: no news.
  if (under_way_.erase(id) == 0 or not services_.panel.comparing() or
      std::holds_alternative<Cancelled>(*state)) {
    return;
  }
  const Member* const member = services_.set.find(id);
  if (member != nullptr) {
    const QString text = services_.panel.state_text(id);
    const QString name = name_of(view::station_of(member->choice));
    services_.panel.announce(text.isEmpty()
                                 ? compare_words::arrived(name)
                                 : QStringLiteral("%1: %2").arg(name, text));
  }
}

}  // namespace mov::app
