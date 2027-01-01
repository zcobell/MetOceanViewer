// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <filesystem>
#include <optional>
#include <vector>

namespace mov::app {

class Sessions;
class SettingsStore;

/// A row of the menu of recent sessions, made plain for display. Registered for
/// QML by ui as `recentSession`.
struct RecentSession {
  Q_GADGET
  Q_PROPERTY(QString name MEMBER name FINAL)
  Q_PROPERTY(QString folder MEMBER folder FINAL)

 public:
  QString name;
  QString folder;
  /// For SessionCommands::openRecent. Not its place in the list, which may be
  /// another by then.
  std::filesystem::path file;

  friend bool operator==(const RecentSession&, const RecentSession&) = default;
};

/// The session files that the user opened or saved last, most recent first, at
/// most view::recent_sessions_cap. They are the user's, kept in the settings,
/// and not in any session.
///
/// It takes no look at the files, which may be on a disk that is slow or away:
/// whoever opens one is told what became of it.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `RecentSessions`. Not final: QML's registration derives from it.
class RecentSessions : public QObject {
  Q_OBJECT
  Q_PROPERTY(
      QList<mov::app::RecentSession> rows READ rows NOTIFY rowsChanged FINAL)

 public:
  /// Records each file that `sessions` opens or saves from now on. Both must
  /// outlive this.
  RecentSessions(SettingsStore& settings, const Sessions& sessions,
                 QObject* parent = nullptr);
  RecentSessions(const RecentSessions&) = delete;
  RecentSessions& operator=(const RecentSessions&) = delete;
  RecentSessions(RecentSessions&&) = delete;
  RecentSessions& operator=(RecentSessions&&) = delete;
  ~RecentSessions() override;

  [[nodiscard]] QList<RecentSession> rows() const;
  /// The file opened or saved last.
  [[nodiscard]] std::optional<std::filesystem::path> last() const;

  Q_INVOKABLE void clear();

 Q_SIGNALS:
  void rowsChanged();

 private:
  SettingsStore& settings_;
  std::vector<std::filesystem::path> files_;
};

}  // namespace mov::app
