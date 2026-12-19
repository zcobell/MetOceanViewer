// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/saved_stations.hpp"

#include <QObject>
#include <QString>
#include <algorithm>
#include <optional>

#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

[[nodiscard]] Toast favorites_full_toast() {
  return Toast{
      .kind = Toast::Kind::info,
      .message =
          Message{.title = QStringLiteral("Favorites are full"),
                  .body = QStringLiteral("You can keep %1 favorite stations. "
                                         "Remove one to add another.")
                              .arg(view::favorites_cap),
                  .details = {}},
      .origin = {}};
}

}  // namespace

// ---- Favorites ----

Favorites::Favorites(SettingsStore& settings, const Selection& selection,
                     NotificationListModel& notifications, QObject* parent)
    : QObject{parent},
      settings_{settings},
      selection_{selection},
      notifications_{notifications} {
  QObject::connect(&selection_, &Selection::changed, this,
                   &Favorites::selectedChanged);
  QObject::connect(&settings_, &SettingsStore::changed, this,
                   &Favorites::selectedChanged);
}

Favorites::~Favorites() = default;

bool Favorites::contains(const view::StationRef& ref) const {
  const std::optional<view::SavedStation> saved = view::saved_station_of(ref);
  if (not saved) {
    return false;
  }
  const auto& favorites = settings_.current().remembered.favorites;
  return std::ranges::find(favorites, *saved) != favorites.end();
}

void Favorites::toggle(const view::StationRef& ref) {
  const std::optional<view::SavedStation> saved = view::saved_station_of(ref);
  if (not saved) {
    return;
  }
  view::FavoriteToggle done{};
  settings_.update([&](view::UserSettings& settings) {
    done = view::toggle_favorite(settings.remembered.favorites, *saved);
  });
  if (done == view::FavoriteToggle::full) {
    notifications_.post(favorites_full_toast());
  }
}

bool Favorites::selectedIsFavorite() const {
  const auto& ref = selection_.current();
  return ref and contains(*ref);
}

bool Favorites::selectedCanBeFavorite() const {
  const auto& ref = selection_.current();
  return ref and view::saved_station_of(*ref).has_value();
}

void Favorites::toggleSelected() {
  if (const auto& ref = selection_.current()) {
    toggle(*ref);
  }
}

// ---- Recents ----

Recents::Recents(SettingsStore& settings, const Selection& selection,
                 QObject* parent)
    : QObject{parent}, settings_{settings}, selection_{selection} {
  QObject::connect(&selection_, &Selection::changed, this, &Recents::record);
  // A station chosen again (search's choice of the station already
  // selected): no change, but it goes first all the same.
  QObject::connect(&selection_, &Selection::revealRequested, this,
                   &Recents::record);
}

Recents::~Recents() = default;

void Recents::record() {
  const auto& ref = selection_.current();
  if (not ref) {
    return;
  }
  if (const auto saved = view::saved_station_of(*ref)) {
    settings_.update([&saved](view::UserSettings& settings) {
      view::record_recent(settings.remembered.recents, *saved);
    });
  }
}

}  // namespace mov::app
