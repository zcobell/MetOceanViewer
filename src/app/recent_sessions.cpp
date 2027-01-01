// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/recent_sessions.hpp"

#include <QDir>
#include <QList>
#include <QObject>
#include <filesystem>
#include <optional>
#include <ranges>

#include "mov/app/session_words.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/view/put_first.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

RecentSessions::RecentSessions(SettingsStore& settings,
                               const Sessions& sessions, QObject* parent)
    : QObject{parent},
      settings_{settings},
      files_{settings.current().remembered.recent_sessions} {
  QObject::connect(&settings, &SettingsStore::changed, this, [this] {
    const auto& now = settings_.current().remembered.recent_sessions;
    if (files_ != now) {
      files_ = now;
      Q_EMIT rowsChanged();
    }
  });
  QObject::connect(&sessions, &Sessions::fileUsed, this,
                   [this](const std::filesystem::path& file) {
                     settings_.update([&file](view::UserSettings& user) {
                       view::put_first(user.remembered.recent_sessions, file,
                                       view::recent_sessions_cap);
                     });
                   });
}

RecentSessions::~RecentSessions() = default;

QList<RecentSession> RecentSessions::rows() const {
  return to_list(
      files_ | std::views::transform([](const std::filesystem::path& file) {
        return RecentSession{.name = session_words::name_of(file),
                             .folder = QDir::toNativeSeparators(to_qstring(
                                 fetch::printable_path(file.parent_path()))),
                             .file = file};
      }));
}

std::optional<std::filesystem::path> RecentSessions::last() const {
  return files_.empty() ? std::nullopt : std::optional{files_.front()};
}

void RecentSessions::clear() {
  settings_.update([](view::UserSettings& settings) {
    settings.remembered.recent_sessions.clear();
  });
}

}  // namespace mov::app
