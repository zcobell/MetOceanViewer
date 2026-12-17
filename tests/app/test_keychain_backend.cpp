// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SecretStore over the real QtKeychain backend (docs/gui-design.md §4.12).
// QtKeychain picks its Linux backend once per process, so each environment
// is its own ctest run of this executable (tests/app/CMakeLists.txt):
//   - no session bus (MOV_TEST_NO_KEYCHAIN=1): the backend-unavailable path
//     and the plain-text fallback, for real. Linux only: elsewhere the
//     platform's keychain would answer.
//   - a private session bus with gnome-keyring's Secret Service, unlocked,
//     in a scratch home (tests/app/with_private_keyring.sh sets
//     MOV_TEST_PRIVATE_KEYRING=1): the libsecret path. On Windows the same
//     case runs against the Credential Manager, under a test service name.
// A case whose environment is not set skips, so running the executable by
// hand never touches the user's own keychain.

#include <qt6keychain/keychain.h>

#include <QCoreApplication>
#include <QObject>
#include <QPromise>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/detail/qt_keychain.hpp"
#include "mov/app/keychain.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/test/env.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

using namespace std::chrono_literals;
using mov::app::KeychainStatus;
using mov::app::Secret;
using mov::app::SecretName;
using mov::app::SecretStorage;
using mov::app::SecretStore;
namespace fs = std::filesystem;

namespace {

// Not the application's service: a test never touches the app's entries.
const QString test_service =
    QStringLiteral("io.github.zcobell.metoceanviewer.tests");

// Each operation must answer well within this (the startup bound is 5 s).
constexpr auto answer_within = 20s;

template <class T>
T finished(QFuture<T> future) {
  auto result = mov::test::drive(std::move(future), answer_within);
  REQUIRE(result.has_value());
  return *std::move(result);
}

bool env_set(const char* name) { return mov::test::env(name) == "1"; }

// A Secret from text known to make one; throws otherwise.
mov::app::Secret secret(std::string_view text) {
  auto made = mov::app::Secret::make(text);
  if (not made) {
    throw std::invalid_argument{"not a secret"};
  }
  return *std::move(made);
}

std::optional<std::string> revealed(
    const std::optional<mov::providers::ApiKey>& key) {
  return key.transform(
      [](const mov::providers::ApiKey& k) { return std::string{k.reveal()}; });
}

// The keychain's own answer to a read, on the keychain thread.
mov::app::KeychainAnswer raw_read(mov::app::Keychain& keychain) {
  auto promise = std::make_shared<QPromise<mov::app::KeychainAnswer>>();
  promise->start();
  auto future = promise->future();
  REQUIRE(mov::app::detail::post_to_keychain_thread(
      [&keychain, promise](QObject& host) {
        keychain.read(host, QStringLiteral("usgs-api-key"),
                      [promise](mov::app::KeychainAnswer answer) {
                        promise->addResult(std::move(answer));
                        promise->finish();
                      });
      }));
  return finished(future);
}

}  // namespace

TEST_CASE("QtKeychain's errors, as the store acts on them", "[app][keychain]") {
  using mov::app::detail::keychain_status;
  CHECK(keychain_status(QKeychain::NoError) == KeychainStatus::ok);
  CHECK(keychain_status(QKeychain::EntryNotFound) == KeychainStatus::not_found);
  CHECK(keychain_status(QKeychain::AccessDeniedByUser) ==
        KeychainStatus::refused);
  CHECK(keychain_status(QKeychain::AccessDenied) == KeychainStatus::refused);
  CHECK(keychain_status(QKeychain::NoBackendAvailable) ==
        KeychainStatus::unavailable);
  CHECK(keychain_status(QKeychain::NotImplemented) ==
        KeychainStatus::unavailable);
  CHECK(keychain_status(QKeychain::OtherError) == KeychainStatus::unavailable);
  CHECK(keychain_status(QKeychain::CouldNotDeleteEntry) ==
        KeychainStatus::failed);
}

TEST_CASE("No keychain backend: the secret goes to the owner-only file",
          "[app][keychain][no_backend]") {
  if (not env_set("MOV_TEST_NO_KEYCHAIN")) {
    SKIP("needs MOV_TEST_NO_KEYCHAIN=1 and no session bus (ctest sets both)");
  }
  const mov::test::MessageCapture capture;
  const mov::test::ScratchDir dir;
  const auto keychain = mov::app::make_system_keychain(test_service);
  // libsecret loads, then fails to reach the bus: QtKeychain's OtherError,
  // which the store counts as no keychain (docs/gui-design.md §4.12).
  const auto raw = raw_read(*keychain);
  CHECK(raw.status == KeychainStatus::unavailable);
  INFO("QtKeychain said: " << raw.detail);
  CHECK_FALSE(raw.detail.empty());

  const SecretStore store{{.keychain = keychain, .fallback_dir = dir / "data"}};
  const auto file = store.fallback_path(SecretName::usgs_api_key);

  const auto none = finished(store.read(SecretName::usgs_api_key));
  REQUIRE(none.has_value());
  CHECK_FALSE(none->secret);
  CHECK(none->storage == SecretStorage::file);

  CHECK(finished(store.write(SecretName::usgs_api_key,
                             secret("k3y-no-backend"))) == SecretStorage::file);
  CHECK(mov::test::read_bytes(file) == "k3y-no-backend\n");
  CHECK((fs::status(file).permissions() & fs::perms::mask) ==
        (fs::perms::owner_read | fs::perms::owner_write));

  mov::app::QtTimerSource timers;
  QObject context;
  const auto outcome =
      finished(mov::app::load_usgs_key(store, timers, context, 5s));
  REQUIRE(std::holds_alternative<mov::app::UsgsKeyFound>(outcome));
  CHECK(std::get<mov::app::UsgsKeyFound>(outcome).storage ==
        SecretStorage::file);
  CHECK(revealed(mov::app::usgs_key_of(outcome)) == "k3y-no-backend");

  REQUIRE(finished(store.remove(SecretName::usgs_api_key)).has_value());
  CHECK_FALSE(fs::exists(file));
  CHECK_FALSE(capture.any_contains("k3y-no-backend"));
}

TEST_CASE("A real keychain keeps the secret, and no file is written",
          "[app][keychain][real]") {
#if defined(__APPLE__)
  SKIP("macOS: a test binary's keychain access may prompt; not run");
#elif !defined(_WIN32)
  if (not env_set("MOV_TEST_PRIVATE_KEYRING")) {
    SKIP("needs a private Secret Service (tests/app/with_private_keyring.sh)");
  }
#endif
  const mov::test::MessageCapture capture;
  const mov::test::ScratchDir dir;
  const SecretStore store{
      {.keychain = mov::app::make_system_keychain(test_service),
       .fallback_dir = dir / "data"}};
  const auto file = store.fallback_path(SecretName::usgs_api_key);
  // A test entry a failed earlier run left behind.
  const auto stale = finished(store.remove(SecretName::usgs_api_key));
  CHECK(stale.has_value());

  const auto none = finished(store.read(SecretName::usgs_api_key));
  REQUIRE(none.has_value());
  CHECK_FALSE(none->secret);
  CHECK(none->storage == SecretStorage::keychain);

  const auto written =
      finished(store.write(SecretName::usgs_api_key, secret("k3y-keychain-1")));
  REQUIRE(written.has_value());
  CHECK(*written == SecretStorage::keychain);
  CHECK_FALSE(fs::exists(file));
  // A second write replaces the first.
  REQUIRE(finished(
      store.write(SecretName::usgs_api_key, secret("k3y-keychain-2"))));
  const auto read = finished(store.read(SecretName::usgs_api_key));
  REQUIRE(read.has_value());
  CHECK(read->secret == Secret::make("k3y-keychain-2"));
  CHECK(read->storage == SecretStorage::keychain);

  mov::app::QtTimerSource timers;
  QObject context;
  const auto outcome =
      finished(mov::app::load_usgs_key(store, timers, context, 5s));
  CHECK(revealed(mov::app::usgs_key_of(outcome)) == "k3y-keychain-2");

  REQUIRE(finished(store.remove(SecretName::usgs_api_key)).has_value());
  const auto gone = finished(store.read(SecretName::usgs_api_key));
  REQUIRE(gone.has_value());
  CHECK_FALSE(gone->secret);
  CHECK_FALSE(capture.any_contains("k3y-keychain"));
}
