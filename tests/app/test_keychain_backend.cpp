// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SecretStore over the real QtKeychain backend (docs/gui-design.md §4.12,
// decision 94). QtKeychain picks its Linux backend once per process, so
// each environment is its own ctest run of this executable
// (tests/app/CMakeLists.txt):
//   - no session bus (MOV_TEST_NO_KEYCHAIN=1): no keychain backend, so the
//     plain-text fallback, for real. Linux only.
//   - a private session bus on which no Secret Service exists or can be
//     activated (tests/app/with_private_keyring.sh --no-secret-service sets
//     MOV_TEST_NO_SECRET_SERVICE=1): no keychain backend either.
//   - a private session bus with gnome-keyring's Secret Service, unlocked,
//     in a scratch home (with_private_keyring.sh sets
//     MOV_TEST_PRIVATE_KEYRING=1): the libsecret path. On Windows the same
//     case runs against the Credential Manager, under a test service name,
//     when MOV_TEST_REAL_KEYCHAIN=1 (CI's Windows job only).
// A case whose environment is not set skips, so running the executable by
// hand never touches the user's own keychain.

#include <qt6keychain/keychain.h>

#include <QFuture>
#include <QObject>
#include <QPromise>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/detail/keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/detail/qt_keychain.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/test/env.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

using namespace std::chrono_literals;
using mov::app::SecretStorage;
using mov::app::SecretStore;
using mov::app::SecretWritten;
using mov::app::detail::KeychainAnswer;
using mov::app::detail::KeychainPlatform;
using mov::app::detail::KeychainStatus;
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
template <class T>
T finished(mov::app::SecretTask<T> task) {
  return finished(std::move(task.result));
}

bool env_set(const char* name) { return mov::test::env(name) == "1"; }

mov::providers::ApiKey key(std::string_view text) {
  auto made = mov::providers::ApiKey::make(text);
  if (not made) {
    throw std::invalid_argument{"not a key"};
  }
  return *std::move(made);
}

std::optional<std::string> revealed(
    const std::optional<mov::providers::ApiKey>& value) {
  return value.transform(
      [](const mov::providers::ApiKey& k) { return std::string{k.reveal()}; });
}

// One raw read on the keychain thread, as SecretStore's queue runs it.
class RawRead final : public mov::app::detail::KeychainTask {
 public:
  explicit RawRead(mov::app::detail::Keychain& keychain) : keychain_{keychain} {
    promise_->start();
  }
  [[nodiscard]] QFuture<KeychainAnswer> future() const {
    return promise_->future();
  }
  void start(QObject& host, std::function<void()> next) noexcept override {
    keychain_.read(host, QStringLiteral("usgs-api-key"),
                   [promise = promise_, next](KeychainAnswer answer) {
                     promise->addResult(std::move(answer));
                     promise->finish();
                     next();
                   });
  }
  void abandon() noexcept override {
    promise_->future().cancel();
    promise_->finish();
  }

 private:
  mov::app::detail::Keychain& keychain_;
  std::shared_ptr<QPromise<KeychainAnswer>> promise_ =
      std::make_shared<QPromise<KeychainAnswer>>();
};

// The keychain's own answer to a read.
KeychainAnswer raw_read(mov::app::detail::Keychain& keychain) {
  auto task = std::make_shared<RawRead>(keychain);
  const QFuture<KeychainAnswer> future = task->future();
  REQUIRE(mov::app::detail::post_to_keychain_thread(task));
  return finished(future);
}

// A store over the system keychain (the test service) and `dir`/data.
SecretStore system_store(const mov::test::ScratchDir& dir) {
  return SecretStore{
      {.keychain = mov::app::detail::make_system_keychain(test_service),
       .fallback_dir = dir / "data"}};
}

// No keychain backend: the store keeps the key in its owner-only file.
void check_file_fallback(const SecretStore& store, const fs::path& file) {
  const auto none = finished(store.read_usgs_key());
  REQUIRE(none.has_value());
  CHECK_FALSE(none->value);
  CHECK(none->storage == SecretStorage::file);

  CHECK(finished(store.write_usgs_key(key("k3y-no-backend"))) ==
        SecretWritten{.storage = SecretStorage::file});
  CHECK(mov::test::read_bytes(file) == "k3y-no-backend\n");
  CHECK((fs::status(file).permissions() & fs::perms::mask) ==
        (fs::perms::owner_read | fs::perms::owner_write));

  mov::app::QtTimerSource timers;
  QObject context;
  const auto outcome =
      finished(mov::app::load_usgs_key(store, timers, context, 5s,
                                       [](const mov::providers::ApiKey&) {})
                   .ended);
  const auto* found = std::get_if<mov::app::UsgsKeyFound>(&outcome);
  REQUIRE(found != nullptr);
  CHECK(found->storage == SecretStorage::file);
  CHECK(revealed(mov::app::usgs_key_of(outcome)) == "k3y-no-backend");

  REQUIRE(finished(store.remove_usgs_key()).has_value());
  CHECK_FALSE(fs::exists(file));
}

}  // namespace

TEST_CASE("QtKeychain's errors, as the store acts on them (D94)",
          "[app][keychain]") {
  using mov::app::detail::keychain_status;
  using mov::app::detail::secret_service_unreachable;
  constexpr auto linux_desktop = KeychainPlatform::linux_desktop;
  CHECK(keychain_status(QKeychain::NoError, "", linux_desktop) ==
        KeychainStatus::ok);
  CHECK(keychain_status(QKeychain::OtherError,
                        "Could not connect: No such file or directory",
                        linux_desktop) == KeychainStatus::unavailable);
  CHECK(keychain_status(QKeychain::OtherError, "Could not connect: x",
                        KeychainPlatform::windows) == KeychainStatus::failed);
  CHECK(keychain_status(QKeychain::OtherError, "The name is not activatable",
                        linux_desktop) == KeychainStatus::failed);
  CHECK(secret_service_unreachable(
      "GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown: The name "
      "org.freedesktop.secrets was not provided by any .service files"));
  CHECK(secret_service_unreachable(
      "GDBus.Error:org.freedesktop.DBus.Error.NameHasNoOwner: x"));
  CHECK(secret_service_unreachable(
      "Cannot autolaunch D-Bus without X11 $DISPLAY"));
  CHECK_FALSE(secret_service_unreachable("Timeout was reached"));
  CHECK_FALSE(secret_service_unreachable(""));
#if defined(__APPLE__)
  constexpr auto expected_platform = KeychainPlatform::apple;
#elif defined(_WIN32)
  constexpr auto expected_platform = KeychainPlatform::windows;
#else
  constexpr auto expected_platform = linux_desktop;
#endif
  CHECK(mov::app::detail::this_platform == expected_platform);
}

TEST_CASE("No session bus: no keychain backend, the owner-only file",
          "[app][keychain][no_backend]") {
  if (not env_set("MOV_TEST_NO_KEYCHAIN")) {
    SKIP("needs MOV_TEST_NO_KEYCHAIN=1 and no session bus (ctest sets both)");
  }
  const mov::test::MessageCapture capture;
  const mov::test::ScratchDir dir;
  // libsecret loads, then cannot reach a bus: QtKeychain's OtherError with
  // GIO's "Could not connect", which is no keychain (decision 94).
  const auto keychain = mov::app::detail::make_system_keychain(test_service);
  const auto raw = raw_read(*keychain);
  INFO("QtKeychain said: " << raw.detail);
  CHECK(raw.status == KeychainStatus::unavailable);
  CHECK(raw.detail.starts_with("Could not connect: "));

  check_file_fallback(system_store(dir), dir / "data" / "usgs-api-key");
  CHECK_FALSE(capture.any_contains("k3y-no-backend"));
}

TEST_CASE("No Secret Service on the bus: no keychain backend, the file",
          "[app][keychain][no_secret_service]") {
  if (not env_set("MOV_TEST_NO_SECRET_SERVICE")) {
    SKIP(
        "needs a bus without a Secret Service "
        "(tests/app/with_private_keyring.sh --no-secret-service)");
  }
  const mov::test::MessageCapture capture;
  const mov::test::ScratchDir dir;
  const auto keychain = mov::app::detail::make_system_keychain(test_service);
  const auto raw = raw_read(*keychain);
  INFO("QtKeychain said: " << raw.detail);
  CHECK(raw.status == KeychainStatus::unavailable);
  CHECK(mov::app::detail::secret_service_unreachable(raw.detail));

  check_file_fallback(system_store(dir), dir / "data" / "usgs-api-key");
  CHECK_FALSE(capture.any_contains("k3y-no-backend"));
}

TEST_CASE("A real keychain keeps the secret, and no file is written",
          "[app][keychain][real]") {
#if defined(__APPLE__)
  SKIP("macOS: a test binary's keychain access may prompt; not run");
#elif defined(_WIN32)
  if (not env_set("MOV_TEST_REAL_KEYCHAIN")) {
    SKIP(
        "needs MOV_TEST_REAL_KEYCHAIN=1 (CI's Windows job): it writes to "
        "the Credential Manager");
  }
#else
  if (not env_set("MOV_TEST_PRIVATE_KEYRING")) {
    SKIP("needs a private Secret Service (tests/app/with_private_keyring.sh)");
  }
#endif
  const mov::test::MessageCapture capture;
  const mov::test::ScratchDir dir;
  const SecretStore store = system_store(dir);
  const fs::path file = dir / "data" / "usgs-api-key";
  // A test entry a failed earlier run left behind.
  CHECK(finished(store.remove_usgs_key()).has_value());

  const auto none = finished(store.read_usgs_key());
  REQUIRE(none.has_value());
  CHECK_FALSE(none->value);
  CHECK(none->storage == SecretStorage::keychain);

  CHECK(finished(store.write_usgs_key(key("k3y-keychain-1"))) ==
        SecretWritten{.storage = SecretStorage::keychain});
  CHECK_FALSE(fs::exists(file));
  // A second write replaces the first.
  REQUIRE(finished(store.write_usgs_key(key("k3y-keychain-2"))));
  const auto read = finished(store.read_usgs_key());
  REQUIRE(read.has_value());
  CHECK(revealed(read->value) == "k3y-keychain-2");
  CHECK(read->storage == SecretStorage::keychain);

  mov::app::QtTimerSource timers;
  QObject context;
  const auto outcome =
      finished(mov::app::load_usgs_key(store, timers, context, 5s,
                                       [](const mov::providers::ApiKey&) {})
                   .ended);
  CHECK(revealed(mov::app::usgs_key_of(outcome)) == "k3y-keychain-2");

  REQUIRE(finished(store.remove_usgs_key()).has_value());
  const auto gone = finished(store.read_usgs_key());
  REQUIRE(gone.has_value());
  CHECK_FALSE(gone->value);
  CHECK_FALSE(capture.any_contains("k3y-keychain"));
}
