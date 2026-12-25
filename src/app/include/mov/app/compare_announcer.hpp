// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <cstddef>
#include <map>
#include <set>

#include "mov/app/compare_set.hpp"
#include "mov/app/message.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class CompareFetch;
class ComparePanel;
class NotificationListModel;

/// What a CompareAnnouncer listens to and speaks through. Each must outlive
/// it.
struct CompareAnnouncerServices {
  const CompareSet& set;
  const CompareFetch& fetch;
  ComparePanel& panel;
  StationSources stations;
  NotificationListModel& toasts;
};

/// Tells of what happens to the compare set (docs/chart-design.md §7.3),
/// whoever did it: the map's Shift-click, search's Shift+Enter, the panel, or a
/// layer that was removed.
///
/// | What happened          | The card shows the set        | It does not |
/// |------------------------|-------------------------------|--------------------|
/// | a station joined       | announced: its row is there   | a toast | | one
/// was refused        | a toast                       | a toast            | |
/// a layer took some away | a toast, one for all of them  | the same | | a
/// fetch ended          | announced, but for a Cancel   | nothing            |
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

  /// The toast's Compare: the card shows the set.
  void act(ActionId id, RequestGeneration generation) override;

 private:
  void on_added(const Member& member, view::CompareSlot slot);
  void on_refused(const view::StationRef& station, AddRefused why);
  void on_layer_forgotten(view::LayerId layer, std::size_t members);
  void on_state_changed(MemberId id);
  /// Shows `message` in place of this object's toast before it.
  void post(Message message);
  [[nodiscard]] QString name_of(const view::StationRef& station) const;

  CompareAnnouncerServices services_;
  /// The members on their way to data.
  std::set<MemberId> under_way_;
  /// The names of the layers that members are of: a layer that is gone has
  /// none.
  std::map<view::LayerId, QString> layers_;
};

}  // namespace mov::app
