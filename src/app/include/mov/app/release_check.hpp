// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include "mov/app/clock.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/version.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// How long a check waits for GitHub's answer before it gives up.
inline constexpr std::chrono::seconds release_check_timeout{30};
/// The startup's check runs only when the last answer is older than this.
inline constexpr std::chrono::hours release_check_interval{24};

/// What ReleaseCheck uses; each outlives it.
struct ReleaseCheckServices {
  providers::UpdateCheck& check;
  /// `updates/enabled` and the last answer (`state/updates/*`).
  SettingsStore& settings;
  NotificationListModel& toasts;
  Clock& clock;
  TimerSource& timers;
  /// The running version (core::running_version() in the application).
  core::RunningVersion running;
};

/// The update check (docs/gui-design.md §4.11, decision 76): GitHub's
/// latest release, asked with the stored ETag, at background priority.
///
/// - start(): the startup's check, after CatalogStartup::ready(), when
///   `updates/enabled` is on and the last answer is over
///   release_check_interval old (or there is none). checkNow() always
///   asks: the user's "Check now", and the Check for updates command.
/// - A check that has no answer within release_check_timeout (from the
///   TimerSource) is cancelled and counts as skipped.
/// - The answer (providers::classify_update) is kept in the settings
///   (view::UpdateRecord): an answer with a release replaces the record; a
///   304 (NotModified) keeps the stored release and moves only the time; a
///   check with no answer (CheckSkipped, or the timeout) changes nothing.
/// - Toasts: a newer release raises one with Details (its notes, as plain
///   text, B23: releaseNotesRequested) and Download (its page:
///   downloadRequested). Nothing else is told unless the user asked: then
///   "up to date" (on a beta or a development build: that no release is newer),
///   the stored release again after a 304, or that the check could not run.
///
/// A check while one runs joins it (a request makes it told). Each check
/// withdraws the toasts of the one before. GUI thread (the Network's).
/// Registered for QML by ui as the uncreatable type `ReleaseCheck`. Not
/// final: QML's registration derives from it.
class ReleaseCheck : public ToastSource {
  Q_OBJECT
  /// `updates/enabled`: the startup's check runs.
  Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed FINAL)
  /// A check is under way.
  Q_PROPERTY(bool checking READ checking NOTIFY changed FINAL)
  Q_PROPERTY(Status status READ status NOTIFY changed FINAL)
  /// "5.0.0", "5.0.0-beta.1", "5.0.0-dev+abc1234".
  Q_PROPERTY(QString runningVersion READ runningVersion CONSTANT FINAL)
  /// The running version is a release. If not, Status::Current says only that
  /// no release is newer: GitHub's latest is never a newer beta.
  Q_PROPERTY(bool runsRelease READ runsRelease CONSTANT FINAL)
  /// The latest release's version, "" when none is known.
  Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed FINAL)
  /// The latest release's page, empty when none is known.
  Q_PROPERTY(QUrl releaseUrl READ releaseUrl NOTIFY changed FINAL)
  /// When the last answer came, invalid before the first.
  Q_PROPERTY(QDateTime lastChecked READ lastChecked NOTIFY changed FINAL)

 public:
  /// What the stored answer says of the running version.
  enum class Status : quint8 {
    NotChecked,       ///< no answer is stored
    Current,          ///< the latest release is no update for this version
    UpdateAvailable,  ///< it is (core::VersionNumber::is_update_for)
  };
  Q_ENUM(Status)

  /// The update toast's actions.
  static constexpr ActionId details_action{0};
  static constexpr ActionId download_action{1};

  explicit ReleaseCheck(ReleaseCheckServices services,
                        QObject* parent = nullptr);
  ReleaseCheck(const ReleaseCheck&) = delete;
  ReleaseCheck& operator=(const ReleaseCheck&) = delete;
  ReleaseCheck(ReleaseCheck&&) = delete;
  ReleaseCheck& operator=(ReleaseCheck&&) = delete;
  ~ReleaseCheck() override;

  /// The startup's check (see the class comment); silent unless it finds a
  /// newer release.
  void start();
  /// The user's check: always asks, and tells the outcome.
  Q_INVOKABLE void checkNow();

  [[nodiscard]] bool enabled() const noexcept;
  /// Stores `updates/enabled`.
  void setEnabled(bool on);
  [[nodiscard]] bool checking() const noexcept { return running_.has_value(); }
  [[nodiscard]] Status status() const noexcept;
  [[nodiscard]] QString runningVersion() const;
  [[nodiscard]] bool runsRelease() const noexcept {
    return core::is_finished(running_version_);
  }
  [[nodiscard]] QString latestVersion() const;
  [[nodiscard]] QUrl releaseUrl() const;
  [[nodiscard]] QDateTime lastChecked() const;

  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  void changed();
  /// Details: `notes` are the release's raw text, to be shown as plain
  /// text only (B23); `url` its page, for the notes' Download.
  void releaseNotesRequested(const QString& title, const QString& notes,
                             const QUrl& url);
  /// Download: the release's page, always on the project's releases page
  /// (io::wire::github::release_page_prefix).
  void downloadRequested(const QUrl& url);

 private:
  /// A check under way.
  struct Running {
    /// The user asked (checkNow) for it, or joined it.
    bool requested;
  };
  /// The newer release this session has heard of, with its notes, for the
  /// toast's actions.
  struct Announced {
    RequestGeneration generation;
    core::VersionNumber version;
    QString url;
    QString notes;
  };

  void run(bool requested);
  void settle(std::uint64_t generation,
              const providers::Result<fetch::github::Release>& result);
  void on_timeout();
  /// The check is over: the timer stops, the chain is dropped.
  [[nodiscard]] bool end_run();
  void store(const view::UpdateRecord& record);
  void announce(core::VersionNumber version, const QString& url,
                const std::optional<QString>& notes);
  void tell(Toast::Kind kind, Message message);
  void tell_up_to_date();
  /// The warning a check the user asked for ends with when it got no answer.
  void tell_not_checked(QString why);
  [[nodiscard]] const std::optional<view::UpdateRecord>& record() const;

  providers::UpdateCheck* check_;
  SettingsStore* settings_;
  NotificationListModel* toasts_;
  Clock* clock_;
  core::RunningVersion running_version_;
  std::unique_ptr<Timer> timeout_;
  std::optional<Running> running_;
  std::uint64_t generation_ = 0;
  providers::KeptChain chain_;
  std::optional<Announced> announced_;
};

}  // namespace mov::app
