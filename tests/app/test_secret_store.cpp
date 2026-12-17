// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SecretStore's policy over a fake keychain, the startup's bounded read of
// the USGS key, and the key's way to the Network (docs/gui-design.md
// §4.12). The real QtKeychain backend: test_keychain_backend.cpp.

#include <QFuture>
#include <QObject>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/keychain.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/io/key_file.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

using namespace std::chrono_literals;
using mov::app::Keychain;
using mov::app::KeychainAnswer;
using mov::app::KeychainFailed;
using mov::app::KeychainRefused;
using mov::app::KeychainStatus;
using mov::app::Secret;
using mov::app::SecretError;
using mov::app::SecretName;
using mov::app::SecretRead;
using mov::app::SecretStorage;
using mov::app::SecretStore;
using mov::test::ScratchDir;
namespace fs = std::filesystem;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

// A keychain in memory. `mode` decides every answer: `working` keeps
// entries; the others answer with that status, or (hang) never, holding the
// callback until release_held(). It records whether each call ran on the
// keychain thread. Called on the keychain thread, read by the test after a
// future finished: a mutex guards it all.
class FakeKeychain final : public Keychain {
 public:
  enum class Mode : std::uint8_t {
    working,
    unavailable,
    refused,
    failed,
    hang
  };

  explicit FakeKeychain(Mode mode) : mode_{mode} {}

  void read(QObject& /*host*/, const QString& account, Done done) override {
    answer(account, std::move(done), [&](std::map<QString, Secret>& entries) {
      const auto found = entries.find(account);
      if (found == entries.end()) {
        return KeychainAnswer{.status = KeychainStatus::not_found};
      }
      return KeychainAnswer{.status = KeychainStatus::ok,
                            .secret = found->second};
    });
  }
  void write(QObject& /*host*/, const QString& account, const Secret& secret,
             Done done) override {
    answer(account, std::move(done), [&](std::map<QString, Secret>& entries) {
      entries.insert_or_assign(account, secret);
      return KeychainAnswer{.status = KeychainStatus::ok};
    });
  }
  void remove(QObject& /*host*/, const QString& account, Done done) override {
    answer(account, std::move(done), [&](std::map<QString, Secret>& entries) {
      return KeychainAnswer{.status = entries.erase(account) == 1
                                          ? KeychainStatus::ok
                                          : KeychainStatus::not_found};
    });
  }

  [[nodiscard]] std::optional<Secret> entry(const QString& account) const {
    const std::lock_guard lock{mutex_};
    const auto found = entries_.find(account);
    return found == entries_.end() ? std::nullopt
                                   : std::optional{found->second};
  }
  [[nodiscard]] std::size_t calls() const {
    const std::lock_guard lock{mutex_};
    return on_keychain_thread_.size();
  }
  [[nodiscard]] bool all_on_keychain_thread() const {
    const std::lock_guard lock{mutex_};
    return std::ranges::all_of(on_keychain_thread_, [](bool b) { return b; });
  }
  /// Destroys the held callbacks unrun: their futures finish cancelled.
  void release_held() {
    std::vector<Done> held;
    {
      const std::lock_guard lock{mutex_};
      held.swap(held_);
    }
  }
  /// Answers the held callbacks with `status`.
  void answer_held(KeychainStatus status) {
    std::vector<Done> held;
    {
      const std::lock_guard lock{mutex_};
      held.swap(held_);
    }
    for (const Done& done : held) {
      done(KeychainAnswer{.status = status});
    }
  }

 private:
  template <class Working>
  void answer(const QString& /*account*/, Done done, Working working) {
    KeychainAnswer reply{.status = KeychainStatus::ok};
    {
      const std::lock_guard lock{mutex_};
      on_keychain_thread_.push_back(mov::app::detail::on_keychain_thread());
      switch (mode_) {
        case Mode::working:
          reply = working(entries_);
          break;
        case Mode::unavailable:
          reply = {.status = KeychainStatus::unavailable,
                   .detail = "no keychain here"};
          break;
        case Mode::refused:
          reply = {.status = KeychainStatus::refused,
                   .detail = "the user said no"};
          break;
        case Mode::failed:
          reply = {.status = KeychainStatus::failed,
                   .detail = "could not delete"};
          break;
        case Mode::hang:
          held_.push_back(std::move(done));
          return;
      }
    }
    done(std::move(reply));
  }

  mutable std::mutex mutex_;
  Mode mode_;
  std::map<QString, Secret> entries_;
  std::vector<bool> on_keychain_thread_;
  std::vector<Done> held_;
};

struct Fixture {
  explicit Fixture(FakeKeychain::Mode mode)
      : keychain{std::make_shared<FakeKeychain>(mode)},
        store{{.keychain = keychain, .fallback_dir = dir / "data"}} {}

  [[nodiscard]] fs::path file() const {
    return store.fallback_path(SecretName::usgs_api_key);
  }

  ScratchDir dir;
  std::shared_ptr<FakeKeychain> keychain;
  SecretStore store;
};

// A Secret from text known to make one; throws otherwise.
mov::app::Secret secret(std::string_view text) {
  auto made = mov::app::Secret::make(text);
  if (not made) {
    throw std::invalid_argument{"not a secret"};
  }
  return *std::move(made);
}

// What an optional Secret or ApiKey holds, to compare.
template <class T>
std::optional<std::string> revealed(const std::optional<T>& value) {
  return value.transform([](const T& v) { return std::string{v.reveal()}; });
}

template <class T>
T finished(QFuture<T> future) {
  auto result = mov::test::drive(std::move(future), 10s);
  REQUIRE(result.has_value());
  return *std::move(result);
}

SecretRead read_ok(const SecretStore& store) {
  auto read = finished(store.read(SecretName::usgs_api_key));
  REQUIRE(read.has_value());
  return *std::move(read);
}

const QString usgs_account = QStringLiteral("usgs-api-key");

}  // namespace

TEST_CASE("Secret: trimmed, not empty, what the file can keep",
          "[app][secret_store]") {
  CHECK(revealed(Secret::make("  k3y \n")) == "k3y");
  CHECK_FALSE(Secret::make(" \t\n"));
  CHECK_FALSE(Secret::make(""));
  CHECK(Secret::make(std::string(Secret::max_bytes, 'k')));
  CHECK_FALSE(Secret::make(std::string(Secret::max_bytes + 1, 'k')));
  CHECK(mov::app::account_name(SecretName::usgs_api_key) == "usgs-api-key");
  CHECK(mov::app::account_name(SecretName::mapbox_token) == "mapbox-token");
}

TEST_CASE("A working keychain keeps the secret; no file is written",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::working};
  auto none = read_ok(f.store);
  CHECK_FALSE(none.secret);
  CHECK(none.storage == SecretStorage::keychain);

  CHECK(finished(f.store.write(SecretName::usgs_api_key, secret("k3y-a"))) ==
        SecretStorage::keychain);
  CHECK(f.keychain->entry(usgs_account) == secret("k3y-a"));
  CHECK_FALSE(fs::exists(f.file()));
  const auto read = read_ok(f.store);
  CHECK(read.secret == secret("k3y-a"));
  CHECK(read.storage == SecretStorage::keychain);

  REQUIRE(finished(f.store.remove(SecretName::usgs_api_key)).has_value());
  CHECK_FALSE(f.keychain->entry(usgs_account));
  CHECK_FALSE(read_ok(f.store).secret);
  // Every keychain call ran on the keychain thread, not the test's.
  CHECK(f.keychain->calls() == 5);
  CHECK(f.keychain->all_on_keychain_thread());
  CHECK_FALSE(mov::app::detail::on_keychain_thread());
}

TEST_CASE("Writing to a keychain removes the plain-text copy",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::working};
  fs::create_directories(f.file().parent_path());
  REQUIRE(mov::io::write_key_file(f.file(), "old-plain-key"));
  // A key kept in the file while no keychain worked is still found.
  const auto before = read_ok(f.store);
  CHECK(before.secret == secret("old-plain-key"));
  CHECK(before.storage == SecretStorage::file);

  CHECK(finished(f.store.write(SecretName::usgs_api_key, secret("new"))) ==
        SecretStorage::keychain);
  CHECK_FALSE(fs::exists(f.file()));
  CHECK(read_ok(f.store).secret == secret("new"));
}

TEST_CASE("Without a keychain the secret goes to an owner-only file (D35)",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::unavailable};
  const auto none = read_ok(f.store);
  CHECK_FALSE(none.secret);
  CHECK(none.storage == SecretStorage::file);

  // The directory is made on the first write.
  CHECK_FALSE(fs::exists(f.file().parent_path()));
  CHECK(finished(f.store.write(SecretName::usgs_api_key, secret("k3y-b"))) ==
        SecretStorage::file);
  CHECK(mov::test::read_bytes(f.file()) == "k3y-b\n");
#if !defined(_WIN32)
  CHECK((fs::status(f.file()).permissions() & fs::perms::mask) ==
        (fs::perms::owner_read | fs::perms::owner_write));
#endif
  const auto read = read_ok(f.store);
  CHECK(read.secret == secret("k3y-b"));
  CHECK(read.storage == SecretStorage::file);

  REQUIRE(finished(f.store.remove(SecretName::usgs_api_key)).has_value());
  CHECK_FALSE(fs::exists(f.file()));
  // Removing what is not there is no error.
  CHECK(finished(f.store.remove(SecretName::usgs_api_key)).has_value());
  // The Mapbox token has its own file.
  CHECK(finished(f.store.write(SecretName::mapbox_token, secret("pk.t"))) ==
        SecretStorage::file);
  CHECK(f.store.fallback_path(SecretName::mapbox_token).filename() ==
        "mapbox-token");
  CHECK(fs::exists(f.store.fallback_path(SecretName::mapbox_token)));
  CHECK_FALSE(fs::exists(f.file()));
}

TEST_CASE("The fallback file's problems are errors, not secrets",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::unavailable};
  fs::create_directories(f.file().parent_path());
  SECTION("white space only is nothing stored") {
    mov::test::write_bytes(f.file(), " \n");
#if !defined(_WIN32)
    fs::permissions(f.file(), fs::perms::owner_read | fs::perms::owner_write);
#endif
    CHECK_FALSE(read_ok(f.store).secret);
  }
#if !defined(_WIN32)
  SECTION("a file others may read is refused, as the CLI's") {
    REQUIRE(mov::io::write_key_file(f.file(), "k3y"));
    fs::permissions(f.file(), fs::perms::group_read, fs::perm_options::add);
    const auto read = finished(f.store.read(SecretName::usgs_api_key));
    REQUIRE_FALSE(read.has_value());
    const auto* error = std::get_if<mov::io::KeyFileError>(&read.error());
    REQUIRE(error != nullptr);
    CHECK(error->code == mov::io::KeyFileErrc::readable_by_others);
  }
  SECTION("a directory that cannot be made") {
    const Fixture blocked{FakeKeychain::Mode::unavailable};
    mov::test::write_bytes(blocked.file().parent_path(), "a file, not a dir");
    const auto written =
        finished(blocked.store.write(SecretName::usgs_api_key, secret("k3y")));
    REQUIRE_FALSE(written.has_value());
    const auto* error = std::get_if<mov::io::FileError>(&written.error());
    REQUIRE(error != nullptr);
    CHECK(error->op == mov::io::FileOp::create);
  }
#endif
}

TEST_CASE("A refusing keychain: nothing falls back to the file",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::refused};
  const auto written =
      finished(f.store.write(SecretName::usgs_api_key, secret("k3y")));
  REQUIRE_FALSE(written.has_value());
  CHECK(written.error() ==
        SecretError{KeychainRefused{.detail = "the user said no"}});
  CHECK_FALSE(fs::exists(f.file()));

  fs::create_directories(f.file().parent_path());
  REQUIRE(mov::io::write_key_file(f.file(), "plain"));
  const auto read = finished(f.store.read(SecretName::usgs_api_key));
  REQUIRE_FALSE(read.has_value());
  CHECK(std::holds_alternative<KeychainRefused>(read.error()));
  // Remove takes the file even so, and reports the refusal.
  const auto removed = finished(f.store.remove(SecretName::usgs_api_key));
  REQUIRE_FALSE(removed.has_value());
  CHECK(std::holds_alternative<KeychainRefused>(removed.error()));
  CHECK_FALSE(fs::exists(f.file()));
}

TEST_CASE("A keychain that fails a call reports it", "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::failed};
  const SecretError failed{KeychainFailed{.detail = "could not delete"}};
  CHECK(finished(f.store.remove(SecretName::usgs_api_key)).error() == failed);
  CHECK(finished(f.store.read(SecretName::usgs_api_key)).error() == failed);
  CHECK(finished(f.store.write(SecretName::usgs_api_key, secret("k3y")))
            .error() == failed);
  CHECK_FALSE(fs::exists(f.file()));
}

TEST_CASE("A keychain that never answers blocks no caller",
          "[app][secret_store]") {
  const Fixture f{FakeKeychain::Mode::hang};
  auto read = f.store.read(SecretName::usgs_api_key);
  // read() returned at once; the keychain got the call on its thread.
  REQUIRE(
      mov::test::drive_until([&] { return f.keychain->calls() == 1; }, 10s));
  CHECK_FALSE(read.isFinished());
  // Its late answer still settles the future.
  f.keychain->answer_held(KeychainStatus::not_found);
  CHECK(finished(read).has_value());
  // One destroyed unanswered finishes cancelled.
  auto never = f.store.read(SecretName::usgs_api_key);
  REQUIRE(
      mov::test::drive_until([&] { return f.keychain->calls() == 2; }, 10s));
  f.keychain->release_held();
  CHECK(mov::test::drive(never, 10s).error() ==
        mov::test::DriveError::canceled);
}

// ---- the startup's read of the USGS key -----------------------------------

TEST_CASE("load_usgs_key: the outcomes", "[app][usgs_key]") {
  using mov::app::UsgsKeyAbsent;
  using mov::app::UsgsKeyFailed;
  using mov::app::UsgsKeyFound;
  using mov::app::UsgsKeyUnusable;
  mov::test::ManualTime time{start};
  QObject context;
  const auto load = [&](const SecretStore& store) {
    return finished(mov::app::load_usgs_key(store, time, context, 5s));
  };

  const Fixture working{FakeKeychain::Mode::working};
  const auto absent = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyAbsent>(absent));
  CHECK(std::get<UsgsKeyAbsent>(absent).storage == SecretStorage::keychain);
  CHECK_FALSE(mov::app::usgs_key_of(absent));

  REQUIRE(finished(
      working.store.write(SecretName::usgs_api_key, secret("k3y-for-tests"))));
  const auto found = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyFound>(found));
  CHECK(std::get<UsgsKeyFound>(found).storage == SecretStorage::keychain);
  CHECK(mov::app::usgs_key_of(found) ==
        *mov::providers::ApiKey::make("k3y-for-tests"));

  REQUIRE(finished(
      working.store.write(SecretName::usgs_api_key, secret("not a key"))));
  const auto unusable = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyUnusable>(unusable));
  CHECK(std::get<UsgsKeyUnusable>(unusable).error ==
        mov::providers::ApiKeyError::not_printable);
  CHECK_FALSE(mov::app::usgs_key_of(unusable));

  const Fixture refused{FakeKeychain::Mode::refused};
  const auto failed = load(refused.store);
  REQUIRE(std::holds_alternative<UsgsKeyFailed>(failed));
  CHECK(std::holds_alternative<KeychainRefused>(
      std::get<UsgsKeyFailed>(failed).error));
  // No timer is left running.
  CHECK(time.active_timers() == 0);
}

TEST_CASE("load_usgs_key: a keychain that does not answer times out",
          "[app][usgs_key][timeout]") {
  mov::test::ManualTime time{start};
  QObject context;
  const Fixture f{FakeKeychain::Mode::hang};
  auto outcome = mov::app::load_usgs_key(f.store, time, context, 5s);
  REQUIRE(
      mov::test::drive_until([&] { return f.keychain->calls() == 1; }, 10s));
  time.advance(4999ms);
  CHECK_FALSE(outcome.isFinished());
  time.advance(1ms);
  REQUIRE(outcome.isFinished());
  CHECK(std::holds_alternative<mov::app::UsgsKeyTimedOut>(finished(outcome)));
  CHECK(time.active_timers() == 0);
  // The late answer is dropped: the outcome stays timed out, and the load
  // is gone.
  f.keychain->answer_held(KeychainStatus::not_found);
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  CHECK(outcome.resultCount() == 1);
  CHECK(std::holds_alternative<mov::app::UsgsKeyTimedOut>(finished(outcome)));
  mov::test::flush_deferred_deletes();
  CHECK(context.children().isEmpty());
}

TEST_CASE("load_usgs_key: its context's end cancels it", "[app][usgs_key]") {
  mov::test::ManualTime time{start};
  const Fixture f{FakeKeychain::Mode::hang};
  QFuture<mov::app::UsgsKeyOutcome> outcome;
  {
    QObject context;
    outcome = mov::app::load_usgs_key(f.store, time, context, 5s);
    REQUIRE(
        mov::test::drive_until([&] { return f.keychain->calls() == 1; }, 10s));
  }
  CHECK(outcome.isFinished());
  CHECK(outcome.isCanceled());
  CHECK(time.active_timers() == 0);
  f.keychain->answer_held(KeychainStatus::not_found);
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
}

TEST_CASE("The stored USGS key reaches Network::set_usgs_key",
          "[app][usgs_key]") {
  // The file fallback, as on a Linux desktop without a Secret Service.
  const Fixture f{FakeKeychain::Mode::unavailable};
  REQUIRE(finished(
      f.store.write(SecretName::usgs_api_key, secret("k3y-from-store"))));
  mov::test::ManualTime time{start};
  QObject context;
  const auto outcome =
      finished(mov::app::load_usgs_key(f.store, time, context, 5s));

  auto fake = mov::test::providers::fake_network(
      [](const mov::providers::HttpRequest&) {
        return mov::test::providers::FakeResponse{
            .what =
                mov::test::providers::FakeAnswer{.status = 404, .body = "{}"}};
      });
  fake.network->set_usgs_key(mov::app::usgs_key_of(outcome));
  mov::providers::UsgsProvider usgs{*fake.network};
  REQUIRE(mov::test::providers::finish(
      usgs.series(mov::test::providers::station<mov::core::provider::Usgs>(
          "USGS-01646500"))));
  REQUIRE(fake.log->requests.size() == 1);
  CHECK(revealed(fake.log->requests.front().api_key) == "k3y-from-store");
}

TEST_CASE("No secret reaches a log (PD §8)", "[app][secret_store][logs]") {
  const mov::test::MessageCapture capture;
  {
    const Fixture file{FakeKeychain::Mode::unavailable};
    const Fixture keychain{FakeKeychain::Mode::working};
    const Fixture refused{FakeKeychain::Mode::refused};
    for (const Fixture* f : {&file, &keychain, &refused}) {
      const bool works = f != &refused;
      const auto written = finished(
          f->store.write(SecretName::usgs_api_key, secret("k3y-logged")));
      CHECK(written.has_value() == works);
      const auto read = finished(f->store.read(SecretName::usgs_api_key));
      CHECK(read.has_value() == works);
      mov::test::ManualTime time{start};
      QObject context;
      const auto outcome =
          finished(mov::app::load_usgs_key(f->store, time, context, 5s));
      CHECK(mov::app::usgs_key_of(outcome).has_value() == works);
      const auto removed = finished(f->store.remove(SecretName::usgs_api_key));
      CHECK(removed.has_value() == works);
    }
  }
  CHECK_FALSE(capture.any_contains("k3y-logged"));
}
