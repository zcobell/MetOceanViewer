// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <concepts>
#include <cstddef>
#include <map>
#include <optional>
#include <set>

#include "mov/app/compare_set.hpp"
#include "mov/app/message.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareData;
class ComparePanel;
class NotificationListModel;

/// What a CompareAnnouncer listens to and speaks through. Each must outlive
/// it.
struct CompareAnnouncerServices {
  const CompareSet& set;
  const CompareData& data;
  ComparePanel& panel;
  StationSources stations;
  NotificationListModel& toasts;
};

/// Announces what happens to the compare set (docs/chart-design.md §7.3),
/// whatever caused it: the map's Shift-click, search's Shift+Enter, the panel,
/// or a layer that was removed. Every announcement about the set is made here.
///
/// While the card shows the set, its rows show what happened, and the panel
/// announces it to a screen reader (ComparePanel::announced):
///
/// - a station joined, or the user took it out;
/// - the user took all out, or brought them back: once for all of them;
/// - a station's data did not come, each by itself;
/// - "6 of 6 stations loaded", once, when the last fetch has ended and data
///   have come since it was said last; a Cancel is the user's own, and is not
///   told;
/// - the selected station cannot be added, as the set is full.
///
/// While the card does not show the set, a toast says that a station joined or
/// was taken out, or all were, and offers Compare. Nothing is said about data.
///
/// In both, a toast says that a station was refused, each time anew, and that a
/// removed layer took its stations along, once for all of them.
///
/// A toast announces itself, so nothing is said twice. There is one at a time:
/// the next takes its place, and Compare mode takes away one that offers it.
///
/// GUI thread.
class CompareAnnouncer final : public ToastSource {
  Q_OBJECT

 public:
  explicit CompareAnnouncer(CompareAnnouncerServices services,
                            QObject* parent = nullptr);
  CompareAnnouncer(const CompareAnnouncer&) = delete;
  CompareAnnouncer& operator=(const CompareAnnouncer&) = delete;
  CompareAnnouncer(CompareAnnouncer&&) = delete;
  CompareAnnouncer& operator=(CompareAnnouncer&&) = delete;
  ~CompareAnnouncer() override;

  /// Runs `change`, which puts another session's stations into the set, and
  /// says nothing of it: the user opened a session, and added or removed no
  /// station. A toast about the set before goes.
  template <std::invocable Change>
  void in_silence(Change change) {
    withdraw_toast();
    silent_ = true;
    change();
    silent_ = false;
  }

  /// The toast's Compare: the card shows the set.
  void act(ActionId id, RequestGeneration generation) override;

 private:
  void on_added(const Member& member);
  void on_let_in(const view::StationRef& station, view::CompareSlot slot);
  void on_refused(const view::StationRef& station, AddRefused why);
  void on_taken_out(const view::StationRef& station);
  void on_cleared(std::size_t members);
  void on_layer_forgotten(view::LayerId layer, std::size_t members);
  void on_candidate_changed();
  void on_state_changed(MemberId id);
  /// Says `text` where the user is: in the card, or in a toast.
  void say(const QString& text);
  void withdraw_toast();
  /// Says how many have loaded, when none is on its way any more and data have
  /// come since the last time.
  void tell_loaded();
  /// Shows `message` in place of this object's toast before it.
  void post(Message message);
  [[nodiscard]] QString name_of(const view::StationRef& station) const;

  CompareAnnouncerServices services_;
  /// Within in_silence.
  bool silent_ = false;
  /// The members on their way to data.
  std::set<MemberId> under_way_;
  /// Data have come that tell_loaded has not told of.
  bool arrived_ = false;
  /// The candidate that has no place, once it was told.
  std::optional<view::StationRef> no_place_;
  /// The names of the layers that members are of: a layer that is gone has
  /// none.
  std::map<view::LayerId, QString> layers_;
};

}  // namespace mov::app
