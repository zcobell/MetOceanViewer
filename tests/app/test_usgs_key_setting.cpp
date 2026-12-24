// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS key under Settings › Data sources (mov/app/usgs_key_setting.hpp;
// docs/gui-design.md §4.12) over a SecretStore without a keychain (its
// owner-only file, in a scratch directory): load, save, remove, a text
// that is not a key, and a stored text that is not one. Over a fake
// keychain: a failed read, a keychain that answers past the bound, and a
// Save that supersedes a read still waiting.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string_view>

#include "catalog_test_support.hpp"
#include "fake_keychain.hpp"
#include "mov/app/detail/keychain.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/usgs_key_setting.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using mov::app::UsgsKeySetting;
using mov::test::FakeKeychain;
using mov::test::FakeKeychainState;
using Mode = FakeKeychainState::Mode;
using State = UsgsKeySetting::State;
using namespace std::chrono_literals;

[[nodiscard]] bool idle(const UsgsKeySetting& setting) {
  return mov::test::drive_until(
      [&setting] { return not setting.busy() and not setting.reading(); }, 10s);
}

mov::test::providers::FakeNetwork silent_network() {
  return mov::test::providers::fake_network(
      [](const mov::test::providers::HttpRequest&) {
        return mov::test::providers::FakeResponse{
            .when = mov::test::providers::Hang{}};
      });
}

/// Over the owner-only file: no keychain.
struct Rig {
  Rig() = default;

  [[nodiscard]] bool settle() const { return idle(setting); }

  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::providers::FakeNetwork fake = silent_network();
  mov::app::SecretStore store{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  UsgsKeySetting setting{store, *fake.network, time};
};

/// Over a fake keychain in `mode`.
struct KeychainRig {
  explicit KeychainRig(Mode mode)
      : keychain{std::make_shared<FakeKeychainState>(mode)},
        store{{.keychain = std::make_unique<FakeKeychain>(keychain),
               .fallback_dir = dir / "data"}} {}

  const mov::test::ScratchDir dir;
  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::providers::FakeNetwork fake = silent_network();
  std::shared_ptr<FakeKeychainState> keychain;
  mov::app::SecretStore store;
  UsgsKeySetting setting{store, *fake.network, time};
};

mov::app::detail::Secret secret(std::string_view text) {
  return mov::test::must(mov::app::detail::Secret::make(text));
}

}  // namespace

TEST_CASE("the USGS key: none, saved, read back, removed",
          "[app][usgs_key_setting]") {
  Rig rig;
  CHECK(rig.setting.state() == State::Unknown);
  rig.setting.load();
  CHECK(rig.setting.reading());
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Absent);

  CHECK(rig.setting.save(QStringLiteral("  abc123DEF  ")));
  // One operation at a time.
  CHECK_FALSE(rig.setting.save(QStringLiteral("other")));
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Stored);
  CHECK(rig.setting.message().contains(QStringLiteral("a file only you")));
  // The key is never in what the page shows.
  CHECK_FALSE(rig.setting.message().contains(QStringLiteral("abc123")));

  UsgsKeySetting again{rig.store, *rig.fake.network, rig.time};
  again.load();
  REQUIRE(idle(again));
  CHECK(again.state() == State::Stored);

  rig.setting.remove();
  REQUIRE(rig.settle());
  CHECK(rig.setting.state() == State::Absent);
}

TEST_CASE("a text that is not a key is refused before the store",
          "[app][usgs_key_setting]") {
  Rig rig;
  CHECK_FALSE(rig.setting.save(QStringLiteral("   ")));
  CHECK(rig.setting.message() == QStringLiteral("Enter a key first."));
  CHECK_FALSE(rig.setting.save(QStringLiteral("has space")));
  CHECK(rig.setting.message().startsWith(QStringLiteral("That is not a key")));
  CHECK_FALSE(rig.setting.busy());
  CHECK(rig.setting.state() == State::Unknown);
}

TEST_CASE("a stored text that is not a key is unusable",
          "[app][usgs_key_setting]") {
  Rig rig;
  // What another program might leave: a space inside.
  CHECK(rig.setting.save(QStringLiteral("ok")));
  REQUIRE(rig.settle());
  const auto file = mov::test::must(rig.store.fallback_dir()) / "usgs-api-key";
  REQUIRE(std::filesystem::exists(file));
  std::ofstream{file} << "not a key\n";
  UsgsKeySetting reread{rig.store, *rig.fake.network, rig.time};
  reread.load();
  REQUIRE(idle(reread));
  CHECK(reread.state() == State::Unusable);
}

TEST_CASE("a keychain that fails: the key could not be read",
          "[app][usgs_key_setting]") {
  KeychainRig rig{Mode::failed};
  rig.setting.load();
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.state() == State::Failed);
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("The key could not be read.")));
}

TEST_CASE(
    "a keychain that answers past the bound: the page is usable, the "
    "late answer shown",
    "[app][usgs_key_setting]") {
  KeychainRig rig{Mode::hang};
  rig.setting.load();
  REQUIRE(mov::test::drive_until([&rig] { return rig.keychain->held() == 1; },
                                 10s));
  rig.time.advance(mov::app::usgs_key_setting_bound - 1ms);
  CHECK(rig.setting.reading());
  rig.time.advance(1ms);
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.state() == State::Unknown);
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("The keychain has not answered")));

  rig.keychain->answer_held({.status = FakeKeychainState::KeychainStatus::ok,
                             .secret = secret("k3y-late")});
  REQUIRE(mov::test::drive_until(
      [&rig] { return rig.setting.state() == State::Stored; }, 10s));
  CHECK(rig.setting.message().contains(QStringLiteral("system keychain")));
}

TEST_CASE("Save supersedes a read still waiting", "[app][usgs_key_setting]") {
  KeychainRig rig{Mode::hang};
  rig.setting.load();
  REQUIRE(mov::test::drive_until([&rig] { return rig.keychain->held() == 1; },
                                 10s));
  CHECK(rig.setting.reading());
  // The read stays held; what comes after it answers.
  rig.keychain->set_mode(Mode::working);
  CHECK(rig.setting.save(QStringLiteral("n3w-key")));
  CHECK_FALSE(rig.setting.reading());
  CHECK(rig.setting.busy());

  // The keychain answers the read, then runs the write behind it: the read's
  // answer is dropped, the write's shown.
  rig.keychain->answer_held(
      {.status = FakeKeychainState::KeychainStatus::not_found});
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.state() == State::Stored);
  CHECK(rig.keychain->entry(QStringLiteral("usgs-api-key")) ==
        secret("n3w-key"));
}

TEST_CASE("operations the keychain cancels end, and say so",
          "[app][usgs_key_setting]") {
  KeychainRig rig{Mode::throws};
  const mov::test::MessageCapture messages;
  rig.setting.load();
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.state() == State::Failed);
  CHECK(rig.setting.message().contains(QStringLiteral("cancelled")));

  CHECK(rig.setting.save(QStringLiteral("n3w-key")));
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("The key was not saved: the keychain cancelled")));
  CHECK(rig.setting.state() == State::Failed);

  rig.setting.remove();
  REQUIRE(idle(rig.setting));
  CHECK(rig.setting.message().startsWith(
      QStringLiteral("The key was not removed: the keychain cancelled")));
  CHECK(messages.any_contains("keychain: an operation failed to start"));
}
