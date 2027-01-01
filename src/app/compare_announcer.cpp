// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_announcer.hpp"

#include <QObject>
#include <QString>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/chart_color.hpp"
#include "mov/app/compare_data.hpp"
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
  QObject::connect(&services_.set, &CompareSet::letIn, this,
                   &CompareAnnouncer::on_let_in);
  QObject::connect(&services_.set, &CompareSet::cleared, this,
                   &CompareAnnouncer::on_cleared);
  QObject::connect(
      &services_.set, &CompareSet::restored, this,
      [this](std::size_t members) { say(compare_words::all_back(members)); });
  QObject::connect(&services_.set, &CompareSet::takenOut, this,
                   &CompareAnnouncer::on_taken_out);
  QObject::connect(&services_.set, &CompareSet::layerForgotten, this,
                   &CompareAnnouncer::on_layer_forgotten);
  QObject::connect(&services_.data, &CompareData::stateChanged, this,
                   &CompareAnnouncer::on_state_changed);
  QObject::connect(&services_.panel, &ComparePanel::comparingChanged, this,
                   [this] {
                     arrived_ = false;
                     if (services_.panel.comparing()) {
                       withdraw(only_generation);
                     }
                   });
  QObject::connect(&services_.panel, &ComparePanel::candidateChanged, this,
                   &CompareAnnouncer::on_candidate_changed);
}

CompareAnnouncer::~CompareAnnouncer() = default;

QString CompareAnnouncer::name_of(const view::StationRef& station) const {
  return facts_of(services_.stations, station).name;
}

void CompareAnnouncer::withdraw_toast() { withdraw(only_generation); }

void CompareAnnouncer::say(const QString& text) {
  if (silent_) {
    return;
  }
  if (services_.panel.comparing()) {
    services_.panel.announce(text);
  } else {
    post({.title = text, .body = {}, .details = {}});
  }
}

void CompareAnnouncer::tell_loaded() {
  if (not silent_ and under_way_.empty() and std::exchange(arrived_, false)) {
    services_.panel.announce(services_.panel.loadedText());
  }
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

void CompareAnnouncer::on_added(const Member& member) {
  under_way_.insert(member.id);
  const view::StationRef station = view::station_of(member.choice);
  if (const auto* const project =
          std::get_if<view::ProjectStationRef>(&station)) {
    layers_.insert_or_assign(project->layer,
                             facts_of(services_.stations, station).label);
  }
}

void CompareAnnouncer::on_let_in(const view::StationRef& station,
                                 view::CompareSlot slot) {
  say(compare_words::added(name_of(station), letter_of(slot)));
}

void CompareAnnouncer::on_cleared(std::size_t members) {
  arrived_ = false;  // of stations that are here no more
  say(compare_words::all_taken_out(members));
}

void CompareAnnouncer::on_taken_out(const view::StationRef& station) {
  say(compare_words::taken_out(name_of(station)));
  tell_loaded();  // it may have been the last on its way
}

void CompareAnnouncer::on_candidate_changed() {
  const auto offered = services_.panel.candidate();
  const auto now = offered and not offered->slot
                       ? std::optional{offered->station}
                       : std::nullopt;
  if (std::exchange(no_place_, now) != now and now) {
    services_.panel.announce(QStringLiteral("%1. %2").arg(
        services_.panel.candidateName(), services_.panel.candidateNote()));
  }
}

void CompareAnnouncer::on_refused(const view::StationRef& station,
                                  AddRefused why) {
  // A toast that only changes its body, or nothing, is not heard again.
  withdraw(only_generation);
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
  tell_loaded();
}

void CompareAnnouncer::on_state_changed(MemberId id) {
  const MemberState* const state = services_.data.state(id);
  if (state == nullptr) {
    return;  // a listener before this one took it out
  }
  if (services_.data.takes_cancel(id)) {
    under_way_.insert(id);
    return;
  }
  // Other units change the state of one that has its data: no news.
  if (under_way_.erase(id) == 0 or not services_.panel.comparing()) {
    return;
  }
  const Member* const member = services_.set.find(id);
  if (member == nullptr) {
    return;
  }
  // The user's own Cancel is not told, but it may have been the last one.
  const Unanswered* const in_vain = services_.data.not_refreshed(id);
  const bool cancelled =
      std::holds_alternative<Cancelled>(*state) or
      (in_vain != nullptr and std::holds_alternative<Cancelled>(*in_vain));
  if (not cancelled) {
    const QString problem = services_.panel.problem_text(id);
    if (problem.isEmpty()) {
      arrived_ = true;
    } else {
      services_.panel.announce(QStringLiteral("%1: %2").arg(
          name_of(view::station_of(member->choice)), problem));
    }
  }
  tell_loaded();
}

}  // namespace mov::app
