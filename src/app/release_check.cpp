// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/release_check.hpp"

#include <QFuture>
#include <QString>
#include <QTimeZone>
#include <QUrl>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/to_message.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString version_text(core::VersionNumber v) {
  return QString::fromStdString(std::format("{}.{}.{}", v.major_version,
                                            v.minor_version, v.patch_version));
}

/// The release a fetched answer names.
[[nodiscard]] view::KnownRelease known(
    const io::wire::github::ReleaseInfo& info) {
  return view::KnownRelease{.version = info.version, .url = info.url};
}

}  // namespace

ReleaseCheck::ReleaseCheck(ReleaseCheckServices services, QObject* parent)
    : ToastSource{parent},
      check_{&services.check},
      settings_{&services.settings},
      toasts_{&services.toasts},
      clock_{&services.clock},
      running_version_{services.running},
      timeout_{services.timers.make_timer([this] { on_timeout(); })} {
  // The record and the switch may change elsewhere (FirstRun reads the
  // switch; the file's record is this object's).
  connect(settings_, &SettingsStore::changed, this, &ReleaseCheck::changed);
}

ReleaseCheck::~ReleaseCheck() = default;

void ReleaseCheck::start() {
  if (not enabled()) {
    return;
  }
  if (const auto& last = record()) {
    const auto age = clock_->now() - last->checked;
    // A time in the future (a clock set back) does not hold the check off.
    if (age >= std::chrono::milliseconds::zero() and
        age < release_check_interval) {
      return;
    }
  }
  run(/*requested=*/false);
}

void ReleaseCheck::checkNow() { run(/*requested=*/true); }

bool ReleaseCheck::enabled() const noexcept {
  return settings_->current().preferences.updates_enabled;
}

void ReleaseCheck::setEnabled(bool on) {
  settings_->update(
      [on](view::UserSettings& s) { s.preferences.updates_enabled = on; });
}

ReleaseCheck::Status ReleaseCheck::status() const noexcept {
  const auto& last = record();
  if (not last or not last->latest) {
    return Status::NotChecked;
  }
  return running_version_ < last->latest->version ? Status::UpdateAvailable
                                                  : Status::Current;
}

QString ReleaseCheck::runningVersion() const {
  return version_text(running_version_);
}

QString ReleaseCheck::latestVersion() const {
  const auto& last = record();
  if (not last or not last->latest) {
    return {};
  }
  return version_text(last->latest->version);
}

QUrl ReleaseCheck::releaseUrl() const {
  const auto& last = record();
  if (not last or not last->latest) {
    return {};
  }
  return QUrl{QString::fromStdString(last->latest->url)};
}

QDateTime ReleaseCheck::lastChecked() const {
  const auto& last = record();
  if (not last) {
    return {};
  }
  return QDateTime::fromMSecsSinceEpoch(
      last->checked.time_since_epoch().count(), QTimeZone::UTC);
}

void ReleaseCheck::act(ActionId id, RequestGeneration generation) {
  if (not announced_ or announced_->generation != generation) {
    return;  // a superseded check's toast
  }
  if (id == details_action) {
    Q_EMIT releaseNotesRequested(
        QStringLiteral("Version %1").arg(version_text(announced_->version)),
        announced_->notes, QUrl{announced_->url});
  } else if (id == download_action) {
    Q_EMIT downloadRequested(QUrl{announced_->url});
  }
}

void ReleaseCheck::run(bool requested) {
  if (running_) {
    running_->requested = running_->requested or requested;
    return;
  }
  withdraw(RequestGeneration{generation_});
  const std::uint64_t generation = ++generation_;
  running_ = Running{.requested = requested};
  std::optional<fetch::EntityTag> etag;
  if (const auto& last = record()) {
    etag = last->etag;
  }
  // Before keep(): an answer already at hand settles inside it.
  timeout_->start(release_check_timeout);
  Q_EMIT changed();
  providers::KeptChain chain = providers::keep(
      check_->fetch({.etag = std::move(etag)}), *this,
      [this,
       generation](QFuture<providers::Result<fetch::github::Release>> future) {
        settle(generation, providers::take_finished(future));
      });
  if (running_ and generation == generation_) {
    chain_ = std::move(chain);
  }
}

bool ReleaseCheck::end_run() {
  timeout_->stop();
  chain_ = {};
  const bool requested = running_ and running_->requested;
  running_.reset();
  return requested;
}

void ReleaseCheck::on_timeout() {
  if (not running_) {
    return;
  }
  chain_.cancel();
  if (end_run()) {
    tell(Toast::Kind::warning,
         Message{
             .title = QStringLiteral("Could not check for updates"),
             .body = QStringLiteral("GitHub did not answer within %1 seconds.")
                         .arg(release_check_timeout.count()),
             .details = {}});
  }
  Q_EMIT changed();
}

void ReleaseCheck::settle(
    std::uint64_t generation,
    const providers::Result<fetch::github::Release>& result) {
  if (generation != generation_ or not running_) {
    return;
  }
  const bool requested = end_run();
  const core::Time now = clock_->now();
  std::visit(
      core::Overloaded{
          [&](const providers::UpdateAvailable& a) {
            store({.checked = now, .etag = a.etag, .latest = known(a.release)});
            announce(a.release.version, QString::fromStdString(a.release.url),
                     QString::fromStdString(a.release.notes));
          },
          [&](const providers::NoNewerRelease& n) {
            store({.checked = now,
                   .etag = n.etag,
                   .latest = known(result->value.info)});
            if (requested) {
              tell(Toast::Kind::success,
                   Message{.title = QStringLiteral("You are up to date"),
                           .body = QStringLiteral(
                                       "Version %1 is the latest release.")
                                       .arg(runningVersion()),
                           .details = {}});
            }
          },
          [&](const providers::NotModified&) {
            auto kept = record();
            if (not kept) {
              return;  // a 304 to no ETag: nothing to keep
            }
            kept->checked = now;
            store(*kept);
            if (not requested) {
              return;
            }
            if (kept->latest and running_version_ < kept->latest->version) {
              const bool notes_known =
                  announced_ and announced_->version == kept->latest->version;
              announce(kept->latest->version,
                       QString::fromStdString(kept->latest->url),
                       notes_known ? std::optional{announced_->notes}
                                   : std::nullopt);
            } else {
              tell(Toast::Kind::success,
                   Message{.title = QStringLiteral("You are up to date"),
                           .body = QStringLiteral(
                                       "Version %1 is the latest release.")
                                       .arg(runningVersion()),
                           .details = {}});
            }
          },
          [&](const providers::CheckSkipped& s) {
            if (requested) {
              tell(Toast::Kind::warning,
                   Message{
                       .title = QStringLiteral("Could not check for updates"),
                       .body = to_message(s.why).body,
                       .details = {}});
            }
          }},
      providers::classify_update(result, running_version_));
  Q_EMIT changed();
}

void ReleaseCheck::store(const view::UpdateRecord& record) {
  settings_->update([&record](view::UserSettings& s) {
    s.remembered.last_update_check = record;
  });
}

void ReleaseCheck::announce(core::VersionNumber version, const QString& url,
                            const std::optional<QString>& notes) {
  const RequestGeneration generation{generation_};
  std::vector<ToastAction> actions;
  if (notes) {
    actions.push_back(
        {.label = QStringLiteral("Details"), .id = details_action});
  }
  actions.push_back(
      {.label = QStringLiteral("Download"), .id = download_action});
  announced_ = Announced{.generation = generation,
                         .version = version,
                         .url = url,
                         .notes = notes.value_or(QString{})};
  toasts_->post(Toast{
      .kind = Toast::Kind::info,
      .message =
          {.title = QStringLiteral("Version %1 is available")
                        .arg(version_text(version)),
           .body = QStringLiteral("You have version %1.").arg(runningVersion()),
           .details = {}},
      .origin = ToastOrigin{.source = this,
                            .generation = generation,
                            .actions = std::move(actions)}});
}

void ReleaseCheck::tell(Toast::Kind kind, Message message) {
  toasts_->post(
      Toast{.kind = kind,
            .message = std::move(message),
            .origin = ToastOrigin{.source = this,
                                  .generation = RequestGeneration{generation_},
                                  .actions = {}}});
}

const std::optional<view::UpdateRecord>& ReleaseCheck::record() const {
  return settings_->current().remembered.last_update_check;
}

}  // namespace mov::app
