// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS key under Settings › Data sources (mov/app/usgs_key_setting.hpp;
// docs/gui-design.md §4.12) over a SecretStore without a keychain (its
// owner-only file, in a scratch directory): load, save, remove, a text
// that is not a key, and a stored text that is not one.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "mov/app/secret_store.hpp"
#include "mov/app/usgs_key_setting.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using mov::app::UsgsKeySetting;
using State = UsgsKeySetting::State;
using namespace std::chrono_literals;

struct Rig {
  Rig() = default;

  [[nodiscard]] bool settle() {
    return mov::test::drive_until([this] { return not setting.busy(); }, 10s);
  }

  const mov::test::ScratchDir dir;
  mov::test::providers::FakeNetwork fake{mov::test::providers::fake_network(
      [](const mov::test::providers::HttpRequest&) {
        return mov::test::providers::FakeResponse{
            .when = mov::test::providers::Hang{}};
      })};
  mov::app::SecretStore store{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  UsgsKeySetting setting{store, *fake.network};
};

}  // namespace

TEST_CASE("the USGS key: none, saved, read back, removed",
          "[app][usgs_key_setting]") {
  Rig rig;
  CHECK(rig.setting.state() == State::Unknown);
  rig.setting.load();
  CHECK(rig.setting.busy());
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

  UsgsKeySetting again{rig.store, *rig.fake.network};
  again.load();
  REQUIRE(mov::test::drive_until([&again] { return not again.busy(); }, 10s));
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
  UsgsKeySetting reread{rig.store, *rig.fake.network};
  reread.load();
  REQUIRE(mov::test::drive_until([&reread] { return not reread.busy(); }, 10s));
  CHECK(reread.state() == State::Unusable);
}
