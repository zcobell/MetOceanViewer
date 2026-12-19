// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/notification_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The user's favorite stations (docs/gui-design.md §4.8): the list in the
/// settings (`state/favorites`), changed through toggle(). The Details
/// header's star toggles the selected station; search's Ctrl Enter toggles
/// a row's. A toggle refused at the cap (view::favorites_cap) raises a
/// toast. The list is kept as the user left it: whether a catalog has an
/// entry is the display's concern (StationSearch), so an entry no catalog
/// names is never pruned when the list is written. GUI thread. Registered
/// for QML by ui as the uncreatable type `Favorites`. Not final: QML's
/// registration derives from it.
class Favorites : public QObject {
  Q_OBJECT
  /// Whether the selected station is a favorite.
  Q_PROPERTY(bool selectedIsFavorite READ selectedIsFavorite NOTIFY
                 selectedChanged FINAL)
  /// Whether the selected station can be a favorite: a catalog station
  /// (a project station belongs to its session).
  Q_PROPERTY(bool selectedCanBeFavorite READ selectedCanBeFavorite NOTIFY
                 selectedChanged FINAL)

 public:
  /// The three must outlive this object.
  Favorites(SettingsStore& settings, const Selection& selection,
            NotificationListModel& notifications, QObject* parent = nullptr);
  Favorites(const Favorites&) = delete;
  Favorites& operator=(const Favorites&) = delete;
  Favorites(Favorites&&) = delete;
  Favorites& operator=(Favorites&&) = delete;
  ~Favorites() override;

  /// Whether `ref` is a favorite (a project station never is).
  [[nodiscard]] bool contains(const view::StationRef& ref) const;
  /// Adds `ref` at the end, or removes it; a project station is ignored.
  /// At the cap nothing is added, and a toast says why.
  void toggle(const view::StationRef& ref);

  [[nodiscard]] bool selectedIsFavorite() const;
  [[nodiscard]] bool selectedCanBeFavorite() const;
  /// toggle() of the selected station; nothing without one.
  Q_INVOKABLE void toggleSelected();

 Q_SIGNALS:
  /// The selection, or whether it is a favorite, may have changed.
  void selectedChanged();

 private:
  SettingsStore& settings_;
  const Selection& selection_;
  NotificationListModel& notifications_;
};

/// The stations selected last (docs/gui-design.md §4.8): each catalog
/// station the selection moves to, or is asked to reveal (a station chosen
/// from search, favorites or recents, even the one already selected), goes
/// first in `state/recents`, at most view::recents_cap. A project station
/// is not recorded. GUI thread.
class Recents : public QObject {
  Q_OBJECT

 public:
  /// Both must outlive this object.
  Recents(SettingsStore& settings, const Selection& selection,
          QObject* parent = nullptr);
  Recents(const Recents&) = delete;
  Recents& operator=(const Recents&) = delete;
  Recents(Recents&&) = delete;
  Recents& operator=(Recents&&) = delete;
  ~Recents() override;

 private:
  void record();

  SettingsStore& settings_;
  const Selection& selection_;
};

}  // namespace mov::app
