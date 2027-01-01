// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/recent_sessions.hpp"

#include <QDir>
#include <QList>
#include <QObject>
#include <cstddef>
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
  QObject::connect(&sessions, &Sessions::fileChanged, this, [this, &sessions] {
    if (const auto file = path_of(sessions.file())) {
      settings_.update([&file](view::UserSettings& user) {
        view::put_first(user.remembered.recent_sessions, *file,
                        view::recent_sessions_cap);
      });
    }
  });
}

RecentSessions::~RecentSessions() = default;

QList<RecentSession> RecentSessions::rows() const {
  return to_list(
      files_ | std::views::transform([](const std::filesystem::path& file) {
        return RecentSession{.name = session_words::name_of(file),
                             .folder = QDir::toNativeSeparators(to_qstring(
                                 fetch::printable_path(file.parent_path())))};
      }));
}

std::optional<std::filesystem::path> RecentSessions::file(int row) const {
  const auto at = static_cast<std::size_t>(row);  // a negative one is too large
  return at < files_.size() ? std::optional{files_[at]} : std::nullopt;
}

void RecentSessions::clear() {
  settings_.update([](view::UserSettings& settings) {
    settings.remembered.recent_sessions.clear();
  });
}

}  // namespace mov::app
