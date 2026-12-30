// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The update check's view-model (mov/app/release_check.hpp;
// docs/gui-design.md §4.11, decision 76) over a FakeTransport and a
// ManualTime: the startup's rule (on from the first launch, at most once a
// day), what each outcome stores and tells, the ETag sent back, the 304
// that keeps the stored release, the skipped check told only when asked,
// the timeout, and the toast's Details and Download.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <utility>

#include "catalog_test_support.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/release_check.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/time.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::NotificationListModel;
using mov::app::ReleaseCheck;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
namespace view = mov::view;
using namespace std::chrono_literals;

constexpr mov::core::VersionNumber running{
    .major_version = 5, .minor_version = 0, .patch_version = 0};
const std::string page =
    "https://github.com/zcobell/MetOceanViewer/releases/tag/v5.1.0";
/// Release notes with markup: shown as plain text, never rendered (B23).
const QString notes = QStringLiteral("<b>Bold</b> & <a href=\"x\">link</a>");

/// GitHub's answer naming `tag`, with an ETag.
FakeResponse release(const std::string& tag) {
  const std::string body =
      R"({"tag_name":")" + tag +
      R"(","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/)" +
      tag + R"(","body":"<b>Bold</b> & <a href=\"x\">link</a>"})";
  return FakeResponse{.what =
                          FakeAnswer{.status = 200,
                                     .body = QByteArray::fromStdString(body),
                                     .etag = "W/\"new\""}};
}

FakeResponse status(int code) {
  return FakeResponse{.what = FakeAnswer{.status = code, .body = ""}};
}

mov::fetch::EntityTag tag(std::string_view text) {
  return mov::test::must(mov::fetch::EntityTag::make(text));
}

/// A stored answer: 5.1.0 (newer) or 5.0.0, `age` before the rig's now.
view::UpdateRecord stored(std::chrono::milliseconds age, bool newer) {
  return view::UpdateRecord{
      .checked = mov::test::app::mid_november() - age,
      .etag = tag("W/\"old\""),
      .latest = view::KnownRelease{
          .version = {.major_version = 5,
                      .minor_version = newer ? 1 : 0,
                      .patch_version = 0},
          .url = newer ? page
                       : "https://github.com/zcobell/MetOceanViewer/releases/"
                         "tag/v5.0.0"}};
}

struct Rig {
  explicit Rig(FakeTransport::Script script,
               const view::UserSettings& initial = view::UserSettings{},
               const mov::core::RunningVersion& version = running)
      : time{mov::test::app::mid_november()},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{
                .clock_start = mov::test::app::mid_november()})},
        settings{initial},
        check{mov::app::ReleaseCheckServices{.check = update,
                                             .settings = settings,
                                             .toasts = model,
                                             .clock = time,
                                             .timers = time,
                                             .running = version}} {}

  [[nodiscard]] bool settle() {
    return mov::test::drive_until([this] { return not check.checking(); }, 30s);
  }
  [[nodiscard]] int toasts() const { return model.rowCount({}); }
  [[nodiscard]] QVariant toast(int role) const {
    return model.data(model.index(0), role);
  }
  [[nodiscard]] const std::optional<view::UpdateRecord>& record() const {
    return settings.current().remembered.last_update_check;
  }

  mov::test::ManualTime time;
  mov::test::providers::FakeNetwork fake;
  mov::providers::UpdateCheck update{*fake.network};
  mov::app::SettingsStore settings;
  NotificationListModel model{time};
  ReleaseCheck check;
};

view::UserSettings with_record(view::UpdateRecord record) {
  view::UserSettings s;
  s.remembered.last_update_check = std::move(record);
  return s;
}

}  // namespace

TEST_CASE("the first launch checks: the check is on by default",
          "[app][release_check]") {
  Rig rig{[](const HttpRequest&) { return release("v5.0.0"); }};
  CHECK(rig.check.enabled());
  CHECK(rig.check.status() == ReleaseCheck::Status::NotChecked);
  rig.check.start();
  CHECK(rig.check.checking());
  REQUIRE(rig.settle());
  REQUIRE(rig.fake.log->requests.size() == 1);
  CHECK_FALSE(rig.fake.log->requests[0].if_none_match);
  // Up to date: stored, and nobody is told.
  CHECK(rig.check.status() == ReleaseCheck::Status::Current);
  const view::UpdateRecord record = mov::test::must(rig.record());
  CHECK(record.checked == rig.time.now());
  CHECK(record.etag == tag("W/\"new\""));
  CHECK(rig.toasts() == 0);
}

TEST_CASE("the startup's check runs at most once a day, and not when off",
          "[app][release_check]") {
  const auto answer = [](const HttpRequest&) { return release("v5.0.0"); };
  SECTION("a day old: checked") {
    Rig rig{answer, with_record(stored(24h, false))};
    rig.check.start();
    REQUIRE(rig.settle());
    CHECK(rig.fake.log->requests.size() == 1);
  }
  SECTION("under a day: not") {
    Rig rig{answer, with_record(stored(24h - 1ms, false))};
    rig.check.start();
    CHECK_FALSE(rig.check.checking());
    CHECK(rig.fake.log->requests.empty());
  }
  SECTION("turned off: not, but Check now still asks") {
    view::UserSettings off;
    off.preferences.updates_enabled = false;
    Rig rig{answer, off};
    rig.check.start();
    CHECK(rig.fake.log->requests.empty());
    rig.check.checkNow();
    REQUIRE(rig.settle());
    CHECK(rig.fake.log->requests.size() == 1);
  }
  SECTION("setEnabled stores the switch") {
    Rig rig{answer};
    rig.check.setEnabled(false);
    CHECK_FALSE(rig.settings.current().preferences.updates_enabled);
  }
}

TEST_CASE("a newer release is stored and told, with Details and Download",
          "[app][release_check]") {
  Rig rig{[](const HttpRequest&) { return release("v5.1.0"); }};
  rig.check.start();
  REQUIRE(rig.settle());
  CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
  CHECK(rig.check.latestVersion() == QStringLiteral("5.1.0"));
  CHECK(rig.check.releaseUrl() == QUrl{QString::fromStdString(page)});
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
        QStringLiteral("Version 5.1.0 is available"));
  CHECK(rig.toast(NotificationListModel::ActionsRole).toStringList() ==
        QStringList{QStringLiteral("Details"), QStringLiteral("Download")});

  std::optional<QString> shown_notes;
  QObject::connect(&rig.check, &ReleaseCheck::releaseNotesRequested,
                   [&shown_notes](const QString& /*title*/, const QString& n) {
                     shown_notes = n;
                   });
  rig.model.act(0, 0);
  // The raw text, markup and all: QML shows it as plain text (B23).
  CHECK(shown_notes == notes);

  rig.check.checkNow();
  REQUIRE(rig.settle());
  std::optional<QUrl> opened;
  QObject::connect(&rig.check, &ReleaseCheck::downloadRequested,
                   [&opened](const QUrl& url) { opened = url; });
  REQUIRE(rig.toasts() == 1);
  rig.model.act(0, 1);
  CHECK(opened == QUrl{QString::fromStdString(page)});
}

TEST_CASE("someone on a beta is told of the release, not of an older one",
          "[app][release_check]") {
  const auto beta = mov::test::must(mov::core::parse_version("5.0.0-beta.1"));
  SECTION("5.0.0 is out") {
    Rig rig{[](const HttpRequest&) { return release("v5.0.0"); }, {}, beta};
    CHECK(rig.check.runningVersion() == QStringLiteral("5.0.0-beta.1"));
    rig.check.start();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("Version 5.0.0 is available"));
    CHECK(rig.toast(NotificationListModel::BodyRole).toString() ==
          QStringLiteral("You have version 5.0.0-beta.1."));
  }
  SECTION("only 4.5.1 is: the beta is newer, and not called a release") {
    Rig rig{[](const HttpRequest&) { return release("v4.5.1"); }, {}, beta};
    rig.check.checkNow();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::Current);
    REQUIRE(rig.toasts() == 1);
    // Not "up to date": GitHub never names a newer beta as its latest.
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("No newer release"));
    CHECK(rig.toast(NotificationListModel::BodyRole).toString() ==
          QStringLiteral("No release is newer than version 5.0.0-beta.1."));
  }
  SECTION("a newer beta, should GitHub name one") {
    Rig rig{
        [](const HttpRequest&) { return release("v5.0.0-beta.2"); }, {}, beta};
    CHECK_FALSE(rig.check.runsRelease());
    rig.check.start();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
    CHECK(rig.toasts() == 1);
  }
}

TEST_CASE("someone on a release is never told of a beta",
          "[app][release_check]") {
  SECTION("a fresh answer that names one") {
    Rig rig{[](const HttpRequest&) { return release("v5.1.0-beta.1"); }};
    CHECK(rig.check.runsRelease());
    rig.check.checkNow();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::Current);
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("You are up to date"));
  }
  SECTION("a stored one that a 304 confirms") {
    view::UpdateRecord record = stored(48h, true);
    record.latest = view::KnownRelease{
        .version = mov::test::must(mov::core::parse_version("5.1.0-beta.1")),
        .url = page};
    Rig rig{[](const HttpRequest&) { return status(304); },
            with_record(record)};
    CHECK(rig.check.status() == ReleaseCheck::Status::Current);
    rig.check.checkNow();
    REQUIRE(rig.settle());
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("You are up to date"));
  }
}

TEST_CASE("someone on a development build is told of releases only",
          "[app][release_check]") {
  const auto build =
      mov::test::must(mov::core::parse_running_version("5.0.0-dev+abc1234"));
  SECTION("of its own numbers") {
    Rig rig{[](const HttpRequest&) { return release("v5.0.0"); }, {}, build};
    CHECK_FALSE(rig.check.runsRelease());
    CHECK(rig.check.runningVersion() == QStringLiteral("5.0.0-dev+abc1234"));
    rig.check.start();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("Version 5.0.0 is available"));
  }
  SECTION("not of a beta") {
    Rig rig{
        [](const HttpRequest&) { return release("v5.1.0-beta.1"); }, {}, build};
    rig.check.checkNow();
    REQUIRE(rig.settle());
    CHECK(rig.check.status() == ReleaseCheck::Status::Current);
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("No newer release"));
  }
  SECTION("nor of a stored one that a 304 confirms") {
    view::UpdateRecord record = stored(48h, true);
    record.latest = view::KnownRelease{
        .version = mov::test::must(mov::core::parse_version("5.1.0-beta.1")),
        .url = page};
    Rig rig{[](const HttpRequest&) { return status(304); }, with_record(record),
            build};
    CHECK(rig.check.status() == ReleaseCheck::Status::Current);
    rig.check.checkNow();
    REQUIRE(rig.settle());
    REQUIRE(rig.toasts() == 1);
    CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
          QStringLiteral("No newer release"));
  }
}

TEST_CASE("NotModified keeps the stored outcome", "[app][release_check]") {
  const view::UpdateRecord before = stored(48h, true);
  Rig rig{[](const HttpRequest&) { return status(304); }, with_record(before)};
  rig.check.start();
  REQUIRE(rig.settle());
  REQUIRE(rig.fake.log->requests.size() == 1);
  // The stored ETag went out as If-None-Match.
  CHECK(rig.fake.log->requests[0].if_none_match == tag("W/\"old\""));
  const view::UpdateRecord after = mov::test::must(rig.record());
  CHECK(after.latest == before.latest);
  CHECK(after.etag == before.etag);
  CHECK(after.checked == rig.time.now());
  CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
  // Told before, when it came: the startup's check says nothing again.
  CHECK(rig.toasts() == 0);

  // Asked for, it tells the stored release; no notes this session, so
  // Download only.
  rig.check.checkNow();
  REQUIRE(rig.settle());
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::ActionsRole).toStringList() ==
        QStringList{QStringLiteral("Download")});
}

TEST_CASE("an ETag goes out only with the release it validated",
          "[app][release_check]") {
  // A record from elsewhere: an ETag, no release. A 304 would confirm
  // nothing, so the check asks afresh and stores what GitHub names.
  view::UpdateRecord orphan = stored(48h, true);
  orphan.latest.reset();
  Rig rig{[](const HttpRequest&) { return release("v5.1.0"); },
          with_record(orphan)};
  rig.check.start();
  REQUIRE(rig.settle());
  REQUIRE(rig.fake.log->requests.size() == 1);
  CHECK_FALSE(rig.fake.log->requests[0].if_none_match);
  CHECK(rig.check.status() == ReleaseCheck::Status::UpdateAvailable);
  CHECK(mov::test::must(rig.record()).etag == tag("W/\"new\""));
}

TEST_CASE("a 304 that confirms no release: Check now says it could not check",
          "[app][release_check]") {
  Rig rig{[](const HttpRequest&) { return status(304); }};
  rig.check.start();
  REQUIRE(rig.settle());
  CHECK(rig.toasts() == 0);
  CHECK_FALSE(rig.record());

  rig.check.checkNow();
  REQUIRE(rig.settle());
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
        QStringLiteral("Could not check for updates"));
  CHECK_FALSE(rig.record());
  CHECK(rig.check.status() == ReleaseCheck::Status::NotChecked);
}

TEST_CASE("CheckSkipped is silent unless the user asked",
          "[app][release_check]") {
  const view::UpdateRecord before = stored(48h, false);
  Rig rig{[](const HttpRequest&) { return status(403); }, with_record(before)};
  rig.check.start();
  REQUIRE(rig.settle());
  CHECK(rig.toasts() == 0);
  CHECK(rig.model.waiting() == 0);
  CHECK(rig.record() == before);  // nothing stored: the next start retries

  rig.check.checkNow();
  REQUIRE(rig.settle());
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
        QStringLiteral("Could not check for updates"));
  CHECK(rig.record() == before);
}

TEST_CASE("Check now tells the user they are up to date",
          "[app][release_check]") {
  Rig rig{[](const HttpRequest&) { return release("v4.5.1"); }};
  rig.check.checkNow();
  REQUIRE(rig.settle());
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::TitleRole).toString() ==
        QStringLiteral("You are up to date"));
  CHECK(rig.check.status() == ReleaseCheck::Status::Current);
  CHECK(rig.check.latestVersion() == QStringLiteral("4.5.1"));
}

TEST_CASE("a check with no answer in 30 s stops; told only when asked",
          "[app][release_check]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  rig.check.start();
  CHECK(rig.check.checking());
  rig.time.advance(mov::app::release_check_timeout - 1ms);
  CHECK(rig.check.checking());
  rig.time.advance(1ms);
  CHECK_FALSE(rig.check.checking());
  CHECK(rig.toasts() == 0);
  CHECK_FALSE(rig.record().has_value());

  rig.check.checkNow();
  // A second request while it runs joins it.
  rig.check.checkNow();
  rig.time.advance(mov::app::release_check_timeout);
  CHECK_FALSE(rig.check.checking());
  REQUIRE(rig.toasts() == 1);
  CHECK(rig.toast(NotificationListModel::BodyRole).toString() ==
        QStringLiteral("GitHub did not answer within 30 seconds."));
  CHECK(mov::test::drive_until(
      [&rig] { return rig.fake.transport->hanging() == 0; }, 30s));
}
