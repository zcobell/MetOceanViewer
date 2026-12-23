// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Mapbox token (mov/app/mapbox_setting.hpp; docs/gui-design.md §4.12,
// §5.1) over a SecretStore without a keychain (its owner-only file, in a
// scratch directory) and a check that answers when told: load and check,
// save after the check, a refused token never stored, remove, and what the
// map may use; a stored token used at once while it is checked, and asked
// again while Mapbox cannot be reached (decision 117). Over a fake keychain:
// a failed read, one past the bound, operations the keychain cancels, a
// removal it refuses. mapbox_verdict's table and mapbox_error_body.

#include <QByteArray>
#include <QObject>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

#include "catalog_test_support.hpp"
#include "fake_keychain.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using mov::app::MapboxSetting;
using mov::app::MapboxVerdict;
using mov::test::FakeKeychain;
using mov::test::FakeKeychainState;
using Mode = FakeKeychainState::Mode;
using State = MapboxSetting::State;
using namespace std::chrono_literals;

const QString token_text = QStringLiteral("pk.eyJ1Ijoib3duZXIifQ.abc");

/// Over the owner-only file: no keychain.
struct Rig {
  Rig() {
    QObject::connect(&setting, &MapboxSetting::usableChanged,
                     [this] { ++usable_changes; });
  }

  /// Drives the loop until the setting is idle or a check waits.
  [[nodiscard]] bool settle() {
    return mov::test::drive_until(
        [this] { return not setting.busy() or check.waiting() > 0; }, 10s);
  }

  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  mov::app::SecretStore store{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  MapboxSetting setting{store, check, time};
  int usable_changes = 0;
};

[[nodiscard]] std::string usable_text(const MapboxSetting& setting) {
  return setting.usable() ? std::string{setting.usable()->reveal()}
                          : std::string{};
}

}  // namespace

TEST_CASE("a check's answer says what Mapbox thinks of the token",
          "[app][mapbox_setting]") {
  using mov::app::mapbox_verdict;
  STATIC_REQUIRE(mapbox_verdict({.status = 200}) == MapboxVerdict::accepted);
  STATIC_REQUIRE(mapbox_verdict({.status = 401, .mapbox_error = true}) ==
                 MapboxVerdict::rejected);
  STATIC_REQUIRE(mapbox_verdict({.status = 403, .mapbox_error = true}) ==
                 MapboxVerdict::rejected);
  // A refusal not in Mapbox's words: a proxy's, a filter's.
  STATIC_REQUIRE(mapbox_verdict({.status = 401}) == MapboxVerdict::unverified);
  STATIC_REQUIRE(mapbox_verdict({.status = 403}) == MapboxVerdict::unverified);
  STATIC_REQUIRE(mapbox_verdict({.status = 404, .mapbox_error = true}) ==
                 MapboxVerdict::unverified);
  STATIC_REQUIRE(mapbox_verdict({.status = 429}) == MapboxVerdict::unverified);
  STATIC_REQUIRE(mapbox_verdict({.status = 503}) == MapboxVerdict::unverified);
  STATIC_REQUIRE(mapbox_verdict({.status = std::nullopt}) ==
                 MapboxVerdict::unreachable);
}

TEST_CASE("a refusal is Mapbox's when it is its JSON error",
          "[app][mapbox_setting]") {
  using mov::app::mapbox_error_body;
  const QByteArray error =
      QByteArrayLiteral(R"({"message":"Not Authorized - Invalid Token"})");
  CHECK(mapbox_error_body("application/json; charset=utf-8", error));
  CHECK(mapbox_error_body("Application/JSON", error));
  CHECK_FALSE(mapbox_error_body("text/html", error));
  CHECK_FALSE(mapbox_error_body("", error));
  CHECK_FALSE(mapbox_error_body("application/json", "<html>no</html>"));
  CHECK_FALSE(mapbox_error_body("application/json", R"(["message"])"));
  CHECK_FALSE(mapbox_error_body("application/json", R"({"message":1})"));
  CHECK_FALSE(mapbox_error_body("application/json", R"({"error":"x"})"));
  CHECK_FALSE(mapbox_error_body("application/json", ""));
  const QByteArray padded = QByteArrayLiteral(R"({"message":")") +
                            QByteArray(mov::app::mapbox_error_body_limit, 'x') +
                            QByteArrayLiteral(R"("})");
  CHECK_FALSE(mapbox_error_body("application/json", padded));
}

TEST_CASE("the Mapbox token: none, saved once checked, read back, removed",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.state() == State::Unknown);
  rig.setting.load();
  CHECK(rig.setting.busy());
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Absent);
  CHECK_FALSE(rig.setting.usable());
  CHECK(rig.check.asked.empty());

  // Saved: asked first, stored after.
  CHECK(rig.setting.save(QStringLiteral("  ") + token_text));
  CHECK_FALSE(rig.setting.save(QStringLiteral("pk.other")));  // one at a time
  REQUIRE(rig.check.asked.size() == 1);
  CHECK(rig.check.asked.front() == token_text.toStdString());
  CHECK_FALSE(std::filesystem::exists(rig.dir / "secrets" / "mapbox-token"));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Accepted);
  CHECK(usable_text(rig.setting) == token_text.toStdString());
  CHECK(rig.usable_changes == 1);
  CHECK(rig.setting.message().contains(QStringLiteral("a file only you")));
  // The token is never in what the page shows.
  CHECK_FALSE(rig.setting.message().contains(QStringLiteral("pk.")));

  // Another session reads it back and uses it at once, while Mapbox is
  // asked again (decision 117).
  MapboxSetting again{rig.store, rig.check, rig.time};
  again.load();
  REQUIRE(
      mov::test::drive_until([&rig] { return rig.check.waiting() == 1; }, 10s));
  CHECK_FALSE(again.busy());
  CHECK(again.state() == State::Checking);
  CHECK(usable_text(again) == token_text.toStdString());
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  CHECK(again.state() == State::Accepted);
  CHECK(usable_text(again) == token_text.toStdString());

  rig.setting.remove();
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Absent);
  CHECK_FALSE(rig.setting.usable());
  CHECK(rig.usable_changes == 2);
}

TEST_CASE("a token Mapbox refuses is not saved, and the stored one stays",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(rig.settle());
  REQUIRE(rig.setting.state() == State::Accepted);

  CHECK(rig.setting.save(QStringLiteral("pk.revoked")));
  REQUIRE(rig.check.answer(MapboxVerdict::rejected));
  REQUIRE(rig.settle());
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("Mapbox refused that token, so it was not saved.")));
  CHECK(rig.setting.state() == State::Accepted);
  CHECK(usable_text(rig.setting) == token_text.toStdString());
  const auto file = mov::test::must(rig.store.fallback_dir()) / "mapbox-token";
  std::ifstream in{file};
  std::string stored;
  std::getline(in, stored);
  CHECK(stored == token_text.toStdString());
}

TEST_CASE("a stored token Mapbox refuses is of no use to the map",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(rig.settle());

  // Deleted in the user's Mapbox account since.
  MapboxSetting next{rig.store, rig.check, rig.time};
  next.load();
  REQUIRE(
      mov::test::drive_until([&rig] { return rig.check.waiting() == 1; }, 10s));
  CHECK(usable_text(next) == token_text.toStdString());  // tried meanwhile
  REQUIRE(rig.check.answer(MapboxVerdict::rejected));
  CHECK(next.state() == State::Rejected);
  CHECK_FALSE(next.usable());
  CHECK(next.message().startsWith(
      QStringLiteral("Mapbox refused the stored token")));
}

TEST_CASE("a token Mapbox's answer says nothing of is tried",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::unverified));
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Unverified);
  CHECK(usable_text(rig.setting) == token_text.toStdString());
  CHECK(rig.setting.message().endsWith(QStringLiteral("the map tries it.")));
}

TEST_CASE("while Mapbox cannot be reached, the token waits and is asked again",
          "[app][mapbox_setting]") {
  Rig rig;
  int saved = 0;
  QObject::connect(&rig.setting, &MapboxSetting::saved, [&saved] { ++saved; });
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  REQUIRE(rig.settle());
  // Stored, and not used until Mapbox answers.
  CHECK(saved == 1);
  CHECK(std::filesystem::exists(rig.dir / "secrets" / "mapbox-token"));
  CHECK(rig.setting.state() == State::Unreachable);
  CHECK_FALSE(rig.setting.usable());
  CHECK(rig.setting.message().contains(
      QStringLiteral("Mapbox cannot be reached")));

  // Asked again after the first wait, then after twice that.
  rig.time.advance(mov::app::mapbox_retry_first - 1ms);
  CHECK(rig.check.waiting() == 0);
  rig.time.advance(1ms);
  REQUIRE(rig.check.waiting() == 1);
  CHECK_FALSE(rig.setting.busy());
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  rig.time.advance(2 * mov::app::mapbox_retry_first - 1ms);
  CHECK(rig.check.waiting() == 0);
  rig.time.advance(1ms);
  REQUIRE(rig.check.waiting() == 1);
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));

  // The network came back: asked at once; Mapbox takes it.
  rig.setting.recheck();
  REQUIRE(rig.check.waiting() == 1);
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  CHECK(rig.setting.state() == State::Accepted);
  CHECK(usable_text(rig.setting) == token_text.toStdString());
  // And no more retries.
  rig.time.advance(mov::app::mapbox_retry_longest);
  CHECK(rig.check.waiting() == 0);
  // recheck() asks only while Mapbox cannot be reached.
  rig.setting.recheck();
  CHECK(rig.check.waiting() == 0);
}

TEST_CASE("the retry's wait doubles up to its longest",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  REQUIRE(rig.settle());
  std::chrono::milliseconds wait = mov::app::mapbox_retry_first;
  for (int i = 0; i < 8; ++i) {
    rig.time.advance(wait - 1ms);
    CHECK(rig.check.waiting() == 0);
    rig.time.advance(1ms);
    REQUIRE(rig.check.waiting() == 1);
    REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
    wait = std::min(wait * 2, mov::app::mapbox_retry_longest);
  }
  CHECK(wait == mov::app::mapbox_retry_longest);
}

TEST_CASE("a Save supersedes the stored token's check",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  REQUIRE(rig.settle());
  rig.time.advance(mov::app::mapbox_retry_first);
  REQUIRE(rig.check.waiting() == 1);  // the retry
  CHECK(rig.setting.save(QStringLiteral("pk.newer")));
  // The retry is stopped; the new token is asked about.
  CHECK(rig.check.cancels == 1);
  REQUIRE(rig.check.waiting() == 1);
  CHECK(rig.check.asked.back() == "pk.newer");
  CHECK(rig.setting.busy());
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(
      mov::test::drive_until([&rig] { return not rig.setting.busy(); }, 10s));
  CHECK(rig.setting.state() == State::Accepted);
  CHECK(usable_text(rig.setting) == "pk.newer");
}

TEST_CASE("a stored token Mapbox cannot be reached for, at startup",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(rig.settle());

  MapboxSetting next{rig.store, rig.check, rig.time};
  int usable_changes = 0;
  QObject::connect(&next, &MapboxSetting::usableChanged,
                   [&usable_changes] { ++usable_changes; });
  next.load();
  REQUIRE(
      mov::test::drive_until([&rig] { return rig.check.waiting() == 1; }, 10s));
  CHECK(next.state() == State::Checking);
  CHECK(usable_changes == 1);
  REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
  CHECK(next.state() == State::Unreachable);
  CHECK_FALSE(next.usable());
  CHECK(usable_changes == 2);
  rig.time.advance(mov::app::mapbox_retry_first);
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  CHECK(next.state() == State::Accepted);
  CHECK(usable_changes == 3);
}

TEST_CASE("a text that is not a token is refused before Mapbox is asked",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK_FALSE(rig.setting.save(QStringLiteral("   ")));
  CHECK(rig.setting.message() == QStringLiteral("Enter a token first."));
  CHECK_FALSE(rig.setting.save(QStringLiteral("pk.a b")));
  CHECK(
      rig.setting.message().startsWith(QStringLiteral("That is not a token")));
  CHECK_FALSE(rig.setting.save(
      QString(static_cast<qsizetype>(mov::app::MapboxToken::max_bytes + 1),
              QLatin1Char{'t'})));
  CHECK(rig.setting.message() ==
        QStringLiteral("That is not a token: it is too long."));
  CHECK_FALSE(rig.setting.save(QStringLiteral("pk.a#b")));
  CHECK(
      rig.setting.message().startsWith(QStringLiteral("That is not a token")));
  CHECK_FALSE(rig.setting.save(QStringLiteral("sk.eyJ1")));
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("That is a secret token (sk.)")));
  CHECK(rig.setting.message().endsWith(
      QStringLiteral("Use a public token: it starts with pk.")));
  CHECK(rig.check.asked.empty());
  CHECK_FALSE(rig.setting.busy());
  CHECK(rig.setting.state() == State::Unknown);
}

TEST_CASE("a stored text that is not a token is unusable",
          "[app][mapbox_setting]") {
  Rig rig;
  CHECK(rig.setting.save(token_text));
  REQUIRE(rig.check.answer(MapboxVerdict::accepted));
  REQUIRE(rig.settle());
  const auto file = mov::test::must(rig.store.fallback_dir()) / "mapbox-token";
  std::ofstream{file} << "not a token\n";
  MapboxSetting reread{rig.store, rig.check, rig.time};
  reread.load();
  REQUIRE(mov::test::drive_until([&reread] { return not reread.busy(); }, 10s));
  CHECK(reread.state() == State::Unusable);
  CHECK_FALSE(reread.usable());
  CHECK(rig.check.waiting() == 0);
}

TEST_CASE("a keychain that fails: the token could not be read",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<FakeKeychainState>(Mode::failed);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting setting{store, check, time};
  setting.load();
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::Failed);
  CHECK(setting.message().startsWith(
      QStringLiteral("The token could not be read.")));
}

TEST_CASE("a keychain that answers past the bound frees the page",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<FakeKeychainState>(Mode::hang);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting setting{store, check, time};
  setting.load();
  REQUIRE(mov::test::drive_until([&] { return keychain->held() == 1; }, 10s));
  time.advance(mov::app::mapbox_setting_bound - 1ms);
  CHECK(setting.busy());
  time.advance(1ms);
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::Unknown);
  CHECK(setting.message().startsWith(
      QStringLiteral("The keychain has not answered")));
  CHECK(setting.message().endsWith(
      QStringLiteral("Its answer shows here when it comes.")));
  // The late answer applies.
  keychain->answer_held(
      {.status = FakeKeychainState::KeychainStatus::not_found});
  REQUIRE(mov::test::drive_until(
      [&setting] { return setting.state() != State::Unknown; }, 10s));
  CHECK(setting.state() == State::Absent);
  CHECK_FALSE(setting.busy());
}

TEST_CASE("a late keychain answer is dropped once a later operation started",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<FakeKeychainState>(Mode::hang);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting setting{store, check, time};
  setting.load();
  REQUIRE(mov::test::drive_until([&] { return keychain->held() == 1; }, 10s));
  time.advance(mov::app::mapbox_setting_bound);
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.save(token_text));
  REQUIRE(check.answer(MapboxVerdict::accepted));
  // The read answers late (nothing stored): dropped, the save came later.
  keychain->answer_held(
      {.status = FakeKeychainState::KeychainStatus::not_found});
  // The keychain runs one job at a time: the write, queued behind the
  // read, starts now.
  REQUIRE(mov::test::drive_until([&] { return keychain->held() == 1; }, 10s));
  CHECK(setting.busy());
  CHECK(setting.state() != State::Absent);
  keychain->answer_held({.status = FakeKeychainState::KeychainStatus::ok});
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::Accepted);
  CHECK(usable_text(setting) == token_text.toStdString());
}

TEST_CASE("operations the keychain cancels end, and say so",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<FakeKeychainState>(Mode::throws);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  const mov::test::MessageCapture messages;
  MapboxSetting setting{store, check, time};

  setting.load();
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::Failed);
  CHECK(setting.message().contains(QStringLiteral("cancelled")));

  CHECK(setting.save(token_text));
  REQUIRE(check.answer(MapboxVerdict::accepted));
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.message().startsWith(
      QStringLiteral("The token was not saved: the keychain cancelled")));
  CHECK_FALSE(setting.usable());

  setting.remove();
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::NotRemoved);
  CHECK(setting.message().startsWith(
      QStringLiteral("The token was not removed: the keychain cancelled")));
  CHECK(messages.any_contains("keychain: an operation failed to start"));
}

TEST_CASE("a removal the keychain refuses: the map stops using the token",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  auto keychain = std::make_shared<FakeKeychainState>(Mode::working);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};
  MapboxSetting setting{store, check, time};
  CHECK(setting.save(token_text));
  REQUIRE(check.answer(MapboxVerdict::accepted));
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  REQUIRE(setting.usable());
  keychain->set_mode(Mode::refused);
  setting.remove();
  // At once, before the keychain answers.
  CHECK_FALSE(setting.usable());
  REQUIRE(
      mov::test::drive_until([&setting] { return not setting.busy(); }, 10s));
  CHECK(setting.state() == State::NotRemoved);
  CHECK_FALSE(setting.usable());
  CHECK(setting.message().startsWith(
      QStringLiteral("The token was not removed.")));
}

TEST_CASE("the token reaches no log", "[app][mapbox_setting]") {
  const mov::test::MessageCapture messages;
  {
    Rig rig;
    CHECK(rig.setting.save(token_text));
    REQUIRE(rig.check.answer(MapboxVerdict::unreachable));
    REQUIRE(rig.settle());
    rig.setting.recheck();
    REQUIRE(rig.check.answer(MapboxVerdict::accepted));
    MapboxSetting again{rig.store, rig.check, rig.time};
    again.load();
    REQUIRE(mov::test::drive_until([&rig] { return rig.check.waiting() == 1; },
                                   10s));
    REQUIRE(rig.check.answer(MapboxVerdict::rejected));
    rig.setting.remove();
    REQUIRE(rig.settle());
  }
  CHECK_FALSE(messages.any_contains(token_text.toStdString()));
}

TEST_CASE("a check that answers after the setting is gone is dropped",
          "[app][mapbox_setting]") {
  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeMapboxCheck check;
  const mov::app::SecretStore store{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  {
    MapboxSetting setting{store, check, time};
    CHECK(setting.save(token_text));
  }
  // Cancelled with it; an answer that came anyway would be dropped.
  CHECK(check.cancels == 1);
  CHECK_FALSE(check.answer(MapboxVerdict::accepted));
  CHECK_FALSE(std::filesystem::exists(dir / "secrets" / "mapbox-token"));
}
