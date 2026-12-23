// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SecretStore's policy over a fake keychain (decisions 35 and 94), its
// keychain thread's queue, the bounded wait and the startup's read of the
// USGS key (docs/gui-design.md §4.12). The real QtKeychain backend:
// test_keychain_backend.cpp; the keychain thread's stop:
// keychain_teardown.cpp.

#include <QFuture>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QTimer>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "fake_keychain.hpp"
#include "mov/app/detail/keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/mapbox_token.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/app/within.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/io/error.hpp"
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
using mov::app::KeychainFailed;
using mov::app::KeychainRefused;
using mov::app::MapboxToken;
using mov::app::NoFallbackDirectory;
using mov::app::SecretReadError;
using mov::app::SecretRemoveError;
using mov::app::SecretStorage;
using mov::app::SecretStore;
using mov::app::SecretTaskStage;
using mov::app::SecretWriteError;
using mov::app::SecretWritten;
using mov::app::StoredSecretInvalid;
using mov::app::detail::KeychainAnswer;
using mov::app::detail::KeychainStatus;
using mov::app::detail::Secret;
using mov::app::detail::SecretName;
using mov::providers::ApiKey;
using mov::test::FakeKeychain;
using mov::test::FakeKeychainState;
using mov::test::ScratchDir;
using Mode = FakeKeychainState::Mode;
namespace fs = std::filesystem;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

static_assert(mov::app::detail::account_name(SecretName::usgs_api_key) ==
              "usgs-api-key");
static_assert(mov::app::detail::account_name(SecretName::mapbox_token) ==
              "mapbox-token");

struct Fixture {
  explicit Fixture(Mode mode)
      : keychain{std::make_shared<FakeKeychainState>(mode)},
        store{{.keychain = std::make_unique<FakeKeychain>(keychain),
               .fallback_dir = dir / "data"}} {}

  [[nodiscard]] fs::path file() const { return dir / "data" / "usgs-api-key"; }
  [[nodiscard]] fs::path mapbox_file() const {
    return dir / "data" / "mapbox-token";
  }
  void put_file(std::string_view text) const {
    fs::create_directories(file().parent_path());
    REQUIRE(mov::io::write_key_file(file(), text));
  }
  // A "file" fs::remove cannot remove: a directory that is not empty.
  void put_undeletable_file() const {
    fs::create_directories(file());
    mov::test::write_bytes(file() / "inside", "x");
  }

  ScratchDir dir;
  std::shared_ptr<FakeKeychainState> keychain;
  SecretStore store;
};

// Values from text known to make them; throw otherwise.
ApiKey key(std::string_view text) {
  auto made = ApiKey::make(text);
  if (not made) {
    throw std::invalid_argument{"not a key"};
  }
  return *std::move(made);
}
MapboxToken token(std::string_view text) {
  auto made = MapboxToken::make(text);
  if (not made) {
    throw std::invalid_argument{"not a token"};
  }
  return *std::move(made);
}
Secret secret(std::string_view text) {
  auto made = Secret::make(text);
  if (not made) {
    throw std::invalid_argument{"not a secret"};
  }
  return *std::move(made);
}

// What an optional value holds, to compare.
template <class T>
std::optional<std::string> revealed(const std::optional<T>& value) {
  return value.transform([](const T& v) { return std::string{v.reveal()}; });
}

// The operation of a file error, if any.
std::optional<mov::io::FileOp> op_of(
    const std::optional<mov::io::FileError>& error) {
  return error.transform([](const mov::io::FileError& e) { return e.op; });
}

template <class T>
T finished(QFuture<T> future) {
  auto result = mov::test::drive(std::move(future), 10s);
  REQUIRE(result.has_value());
  return *std::move(result);
}
template <class T>
T finished(mov::app::SecretTask<T> task) {
  return finished(std::move(task.result));
}

template <class T>
bool cancelled(const QFuture<T>& future) {
  return future.isFinished() and future.isCanceled();
}

mov::app::StoredSecret<ApiKey> read_ok(const SecretStore& store) {
  auto read = finished(store.read_usgs_key());
  REQUIRE(read.has_value());
  return *std::move(read);
}

const QString usgs_account = QStringLiteral("usgs-api-key");

}  // namespace

TEST_CASE("Secret and MapboxToken: trimmed, not empty, bounded",
          "[app][secret_store]") {
  CHECK(revealed(Secret::make("  k3y \n")) == "k3y");
  CHECK_FALSE(Secret::make(" \t\n"));
  CHECK_FALSE(Secret::make(""));
  CHECK(Secret::make(std::string(Secret::max_bytes, 'k')));
  CHECK_FALSE(Secret::make(std::string(Secret::max_bytes + 1, 'k')));
  const Secret from_key{key("k3y")};
  CHECK(from_key.reveal() == "k3y");

  const MapboxToken trimmed = token("  pk.eyJ1 \n");
  CHECK(trimmed.reveal() == "pk.eyJ1");
  CHECK(MapboxToken::make(" ").error() == mov::app::MapboxTokenError::empty);
  CHECK(MapboxToken::make("pk.a b").error() ==
        mov::app::MapboxTokenError::bad_character);
  CHECK(MapboxToken::make("pk.\xc3\xa9").error() ==
        mov::app::MapboxTokenError::bad_character);
  // Only a token's own characters, which the token check and the map send
  // alike: '#' would end the map's URL, '%' and '+' be decoded on one path
  // only.
  for (const char* const text : {"pk.a#b", "pk.a%41", "pk.a+b", "pk.a&b=c"}) {
    INFO(text);
    CHECK(MapboxToken::make(text).error() ==
          mov::app::MapboxTokenError::bad_character);
  }
  const MapboxToken base64url = token("pk.eyJ1Ijoi_x-Y.Zz09");
  CHECK(base64url.reveal() == "pk.eyJ1Ijoi_x-Y.Zz09");
  // A secret token is never sent in a URL.
  CHECK(MapboxToken::make("sk.eyJ1").error() ==
        mov::app::MapboxTokenError::secret);
  const MapboxToken temporary = token("tk.eyJ1");
  CHECK(temporary.reveal() == "tk.eyJ1");
  CHECK(MapboxToken::make(std::string(MapboxToken::max_bytes, 't')));
  CHECK(
      MapboxToken::make(std::string(MapboxToken::max_bytes + 1, 't')).error() ==
      mov::app::MapboxTokenError::too_long);
}

TEST_CASE("A working keychain keeps the secret; no file is written",
          "[app][secret_store]") {
  const Fixture f{Mode::working};
  const auto none = read_ok(f.store);
  CHECK_FALSE(none.value);
  CHECK(none.storage == SecretStorage::keychain);

  CHECK(finished(f.store.write_usgs_key(key("k3y-a"))) ==
        SecretWritten{.storage = SecretStorage::keychain});
  CHECK(f.keychain->entry(usgs_account) == secret("k3y-a"));
  CHECK_FALSE(fs::exists(f.file()));
  const auto read = read_ok(f.store);
  CHECK(revealed(read.value) == "k3y-a");
  CHECK(read.storage == SecretStorage::keychain);
  CHECK_FALSE(read.plain_copy_left);

  REQUIRE(finished(f.store.remove_usgs_key()).has_value());
  CHECK_FALSE(f.keychain->entry(usgs_account));
  CHECK_FALSE(read_ok(f.store).value);
  // Every keychain call ran on the keychain thread, in order.
  CHECK(f.keychain->calls() ==
        std::vector<std::string>{"read", "write", "read", "remove", "read"});
  CHECK(f.keychain->all_on_keychain_thread());
  CHECK_FALSE(mov::app::detail::on_keychain_thread());

  // The Mapbox token, typed the same way, under its own account.
  CHECK(finished(f.store.write_mapbox_token(token("pk.t"))).has_value());
  const auto mapbox = finished(f.store.read_mapbox_token());
  REQUIRE(mapbox.has_value());
  CHECK(revealed(mapbox->value) == "pk.t");
  CHECK(f.keychain->entry(QStringLiteral("mapbox-token")) == secret("pk.t"));
  CHECK_FALSE(f.keychain->entry(usgs_account));
  REQUIRE(finished(f.store.remove_mapbox_token()).has_value());
  CHECK_FALSE(f.keychain->entry(QStringLiteral("mapbox-token")));
}

TEST_CASE("The keychain's entry wins; the plain-text copy goes",
          "[app][secret_store]") {
  const Fixture f{Mode::working};
  SECTION("a key kept in the file while no keychain worked is found") {
    f.put_file("old-plain-key");
    const auto before = read_ok(f.store);
    CHECK(revealed(before.value) == "old-plain-key");
    CHECK(before.storage == SecretStorage::file);
    // A write to the keychain removes the copy.
    CHECK(finished(f.store.write_usgs_key(key("new"))) ==
          SecretWritten{.storage = SecretStorage::keychain});
    CHECK_FALSE(fs::exists(f.file()));
    CHECK(revealed(read_ok(f.store).value) == "new");
  }
  SECTION("a read that finds both removes the copy") {
    f.keychain->put(usgs_account, secret("in-keychain"));
    f.put_file("left-over");
    const auto read = read_ok(f.store);
    CHECK(revealed(read.value) == "in-keychain");
    CHECK(read.storage == SecretStorage::keychain);
    CHECK_FALSE(read.plain_copy_left);
    CHECK_FALSE(fs::exists(f.file()));
  }
  SECTION("a copy that cannot be removed is a warning, not a failure") {
    f.put_undeletable_file();
    const auto written = finished(f.store.write_usgs_key(key("k3y")));
    REQUIRE(written.has_value());
    CHECK(written->storage == SecretStorage::keychain);
    CHECK(op_of(written->plain_copy_left) == mov::io::FileOp::remove);
    CHECK(f.keychain->entry(usgs_account) == secret("k3y"));

    const auto read = read_ok(f.store);
    CHECK(revealed(read.value) == "k3y");
    CHECK(op_of(read.plain_copy_left) == mov::io::FileOp::remove);
  }
}

TEST_CASE("Without a keychain backend the secret goes to an owner-only file",
          "[app][secret_store]") {
  const Fixture f{Mode::unavailable};
  const auto none = read_ok(f.store);
  CHECK_FALSE(none.value);
  CHECK(none.storage == SecretStorage::file);

  // The directory is made on the first write.
  CHECK_FALSE(fs::exists(f.file().parent_path()));
  CHECK(finished(f.store.write_usgs_key(key("k3y-b"))) ==
        SecretWritten{.storage = SecretStorage::file});
  CHECK(mov::test::read_bytes(f.file()) == "k3y-b\n");
#if !defined(_WIN32)
  CHECK((fs::status(f.file()).permissions() & fs::perms::mask) ==
        (fs::perms::owner_read | fs::perms::owner_write));
#endif
  const auto read = read_ok(f.store);
  CHECK(revealed(read.value) == "k3y-b");
  CHECK(read.storage == SecretStorage::file);

  REQUIRE(finished(f.store.remove_usgs_key()).has_value());
  CHECK_FALSE(fs::exists(f.file()));
  // Removing what is not there is no error.
  CHECK(finished(f.store.remove_usgs_key()).has_value());
  // The Mapbox token has its own file.
  CHECK(finished(f.store.write_mapbox_token(token("pk.t"))) ==
        SecretWritten{.storage = SecretStorage::file});
  CHECK(mov::test::read_bytes(f.mapbox_file()) == "pk.t\n");
  CHECK_FALSE(fs::exists(f.file()));
  CHECK(f.store.fallback_dir() == f.dir / "data");
}

TEST_CASE("Once the keychain has answered, nothing falls back (D94)",
          "[app][secret_store][d94]") {
  const Fixture f{Mode::working};
  // The keychain answers (nothing stored)...
  CHECK_FALSE(read_ok(f.store).value);
  // ... then says it is unavailable: a failure, not the file.
  f.keychain->set_mode(Mode::unavailable);
  const auto written = finished(f.store.write_usgs_key(key("k3y")));
  REQUIRE_FALSE(written.has_value());
  CHECK(written.error() ==
        SecretWriteError{KeychainFailed{.detail = "no keychain here"}});
  CHECK_FALSE(fs::exists(f.file()));
  // A file a read would have found is not read either.
  f.put_file("plain");
  const auto read = finished(f.store.read_usgs_key());
  REQUIRE_FALSE(read.has_value());
  CHECK(std::holds_alternative<KeychainFailed>(read.error()));
  // A removal still takes the file, and reports the keychain's failure.
  const auto removed = finished(f.store.remove_usgs_key());
  REQUIRE_FALSE(removed.has_value());
  CHECK(std::holds_alternative<KeychainFailed>(removed.error()));
  CHECK_FALSE(fs::exists(f.file()));
  // Copies share what the keychain answered.
  const SecretStore copy =
      f.store;  // NOLINT(performance-unnecessary-copy-initialization)
  CHECK_FALSE(finished(copy.write_usgs_key(key("k3y"))).has_value());
  CHECK_FALSE(fs::exists(f.file()));
}

TEST_CASE("The fallback file's problems are errors, not secrets",
          "[app][secret_store]") {
  const Fixture f{Mode::unavailable};
  fs::create_directories(f.file().parent_path());
  SECTION("white space only is nothing stored") {
    mov::test::write_bytes(f.file(), " \n");
#if !defined(_WIN32)
    fs::permissions(f.file(), fs::perms::owner_read | fs::perms::owner_write);
#endif
    CHECK_FALSE(read_ok(f.store).value);
  }
  SECTION("a stored text that is not a key") {
    f.put_file("not a key");
    const auto read = finished(f.store.read_usgs_key());
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error() ==
          SecretReadError{StoredSecretInvalid{.storage = SecretStorage::file}});
    // It is not deleted.
    CHECK(fs::exists(f.file()));
  }
#if !defined(_WIN32)
  SECTION("a file others may read is refused, as the CLI's") {
    f.put_file("k3y");
    fs::permissions(f.file(), fs::perms::group_read, fs::perm_options::add);
    const auto read = finished(f.store.read_usgs_key());
    REQUIRE_FALSE(read.has_value());
    const auto* error = std::get_if<mov::io::KeyFileError>(&read.error());
    REQUIRE(error != nullptr);
    CHECK(error->code == mov::io::KeyFileErrc::readable_by_others);
  }
  SECTION("a file others may write is refused") {
    f.put_file("k3y");
    fs::permissions(f.file(), fs::perms::others_write, fs::perm_options::add);
    const auto read = finished(f.store.read_usgs_key());
    REQUIRE_FALSE(read.has_value());
    const auto* error = std::get_if<mov::io::KeyFileError>(&read.error());
    REQUIRE(error != nullptr);
    CHECK(error->code == mov::io::KeyFileErrc::writable_by_others);
  }
  SECTION("a directory that cannot be made") {
    const Fixture blocked{Mode::unavailable};
    mov::test::write_bytes(blocked.file().parent_path(), "a file, not a dir");
    const auto written = finished(blocked.store.write_usgs_key(key("k3y")));
    REQUIRE_FALSE(written.has_value());
    const auto* error = std::get_if<mov::io::FileError>(&written.error());
    REQUIRE(error != nullptr);
    CHECK(error->op == mov::io::FileOp::create);
  }
#endif
}

TEST_CASE("No fallback directory: a write that would fall back fails",
          "[app][secret_store]") {
  auto state = std::make_shared<FakeKeychainState>(Mode::unavailable);
  const SecretStore store{{.keychain = std::make_unique<FakeKeychain>(state),
                           .fallback_dir = std::nullopt}};
  CHECK_FALSE(store.fallback_dir());
  const auto read = read_ok(store);
  CHECK_FALSE(read.value);
  CHECK(read.storage == SecretStorage::file);
  CHECK(finished(store.write_usgs_key(key("k3y"))).error() ==
        SecretWriteError{NoFallbackDirectory{}});
  CHECK(finished(store.remove_usgs_key()).has_value());
}

TEST_CASE("A stored keychain entry that is not a key is reported",
          "[app][secret_store]") {
  const Fixture f{Mode::working};
  f.keychain->put(usgs_account, secret("not a key"));
  CHECK(
      finished(f.store.read_usgs_key()).error() ==
      SecretReadError{StoredSecretInvalid{.storage = SecretStorage::keychain}});
  f.keychain->put(QStringLiteral("mapbox-token"), secret("pk.a b"));
  CHECK(
      finished(f.store.read_mapbox_token()).error() ==
      SecretReadError{StoredSecretInvalid{.storage = SecretStorage::keychain}});
}

TEST_CASE("A refusing keychain: nothing falls back to the file",
          "[app][secret_store]") {
  const Fixture f{Mode::refused};
  const auto written = finished(f.store.write_usgs_key(key("k3y")));
  REQUIRE_FALSE(written.has_value());
  CHECK(written.error() ==
        SecretWriteError{KeychainRefused{.detail = "the user said no"}});
  CHECK_FALSE(fs::exists(f.file()));

  f.put_file("plain");
  const auto read = finished(f.store.read_usgs_key());
  REQUIRE_FALSE(read.has_value());
  CHECK(std::holds_alternative<KeychainRefused>(read.error()));
  // Remove takes the file even so, and reports the refusal.
  const auto removed = finished(f.store.remove_usgs_key());
  REQUIRE_FALSE(removed.has_value());
  CHECK(std::holds_alternative<KeychainRefused>(removed.error()));
  CHECK_FALSE(fs::exists(f.file()));
}

TEST_CASE("A keychain that answers with an error: reported, nothing saved",
          "[app][secret_store]") {
  const Fixture f{Mode::failed};
  const KeychainFailed failed{.detail = "the keychain broke"};
  CHECK(finished(f.store.remove_usgs_key()).error() ==
        SecretRemoveError{failed});
  CHECK(finished(f.store.read_usgs_key()).error() == SecretReadError{failed});
  CHECK(finished(f.store.write_usgs_key(key("k3y"))).error() ==
        SecretWriteError{failed});
  CHECK_FALSE(fs::exists(f.file()));
}

// ---- the keychain thread: never blocks a caller, one job at a time ----------

TEST_CASE("A keychain call that blocks its thread blocks no caller",
          "[app][secret_store][queue]") {
  const Fixture f{Mode::working};
  f.keychain->block_next();
  auto first = f.store.read_usgs_key();
  // read_usgs_key() returned; the keychain thread is stuck in the call.
  REQUIRE(mov::test::drive_until([&] { return f.keychain->blocking(); }, 10s));
  CHECK(first.control.stage() == SecretTaskStage::running);
  // The calling thread's event loop still runs: a timer fires.
  const QObject context;
  bool fired = false;
  QTimer::singleShot(0, &context, [&] { fired = true; });
  REQUIRE(mov::test::drive_until([&] { return fired; }, 10s));
  // A second operation returns at once and waits its turn.
  auto second = f.store.write_usgs_key(key("k3y"));
  CHECK(second.control.stage() == SecretTaskStage::queued);
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  CHECK_FALSE(first.result.isFinished());
  CHECK_FALSE(second.result.isFinished());
  CHECK(second.control.stage() == SecretTaskStage::queued);

  f.keychain->unblock();
  CHECK(finished(first.result).has_value());
  CHECK(finished(second.result).has_value());
  CHECK(f.keychain->calls() == std::vector<std::string>{"read", "write"});
  CHECK(first.control.stage() == SecretTaskStage::done);
  CHECK(second.control.stage() == SecretTaskStage::done);
}

TEST_CASE("A keychain job is done before its future finishes",
          "[app][secret_store][queue]") {
  const Fixture f{Mode::working};
  f.keychain->block_next();
  auto read = f.store.read_usgs_key();
  REQUIRE(mov::test::drive_until([&] { return f.keychain->blocking(); }, 10s));
  // Runs where the future finishes (the keychain thread), as it finishes:
  // the stage a caller sees then.
  std::atomic<SecretTaskStage> seen{SecretTaskStage::queued};
  using Result = decltype(read.result);
  const QFuture<void> watched = read.result.then(
      QtFuture::Launch::Sync,
      [&seen, control = read.control](const Result& /*finished*/) {
        seen.store(control.stage());
      });
  f.keychain->unblock();
  CHECK(finished(read.result).has_value());
  REQUIRE(mov::test::drive_until([&] { return watched.isFinished(); }, 10s));
  CHECK(seen.load() == SecretTaskStage::done);
}

TEST_CASE("One keychain job at a time, in order; each can be stopped",
          "[app][secret_store][queue]") {
  const Fixture f{Mode::hang};
  auto first = f.store.read_usgs_key();
  auto second = f.store.write_usgs_key(key("k3y"));
  auto third = f.store.remove_usgs_key();
  REQUIRE(mov::test::drive_until([&] { return f.keychain->held() == 1; }, 10s));
  CHECK(first.control.stage() == SecretTaskStage::running);
  CHECK(second.control.stage() == SecretTaskStage::queued);
  CHECK(third.control.stage() == SecretTaskStage::queued);

  // Stopping a queued operation: cancelled now, and it never runs.
  second.control.cancel();
  CHECK(cancelled(second.result));
  // A second stop does nothing.
  second.control.cancel();

  // The first answers; the third runs next, the stopped second never.
  f.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::not_found});
  const auto read = finished(first.result);
  REQUIRE(read.has_value());
  CHECK_FALSE(read->value);
  REQUIRE(mov::test::drive_until([&] { return f.keychain->held() == 1; }, 10s));
  CHECK(f.keychain->calls() == std::vector<std::string>{"read", "remove"});
  CHECK(second.control.stage() == SecretTaskStage::done);
  CHECK(third.control.stage() == SecretTaskStage::running);

  // Stopping a running operation: cancelled now; its answer is dropped,
  // and the next one runs after it.
  third.control.cancel();
  CHECK(cancelled(third.result));
  auto fourth = f.store.read_usgs_key();
  CHECK(fourth.control.stage() == SecretTaskStage::queued);
  f.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::ok});
  REQUIRE(mov::test::drive_until([&] { return f.keychain->held() == 1; }, 10s));
  CHECK(cancelled(third.result));
  CHECK(third.control.stage() == SecretTaskStage::done);
  f.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::not_found});
  CHECK(finished(fourth.result).has_value());

  // A default control controls nothing.
  const mov::app::SecretControl none;
  none.cancel();
  CHECK(none.stage() == SecretTaskStage::done);
}

// ---- the bounded wait ---------------------------------------------------

TEST_CASE(
    "bounded: the answer within the bound, or TimedOut and later the "
    "answer",
    "[app][within]") {
  mov::test::ManualTime time{start};
  QObject context;
  SECTION("in time") {
    QPromise<int> work;
    work.start();
    auto waits = mov::app::bounded(work.future(), time, context, 5s);
    time.advance(4s);
    work.addResult(7);
    work.finish();
    CHECK(finished(waits.within_bound) == mov::app::Within<int>{7});
    CHECK(finished(waits.answer) == 7);
    CHECK(time.active_timers() == 0);
  }
  SECTION("late") {
    QPromise<int> work;
    work.start();
    auto waits = mov::app::bounded(work.future(), time, context, 5s);
    time.advance(4999ms);
    CHECK_FALSE(waits.within_bound.isFinished());
    time.advance(1ms);
    CHECK(finished(waits.within_bound) ==
          mov::app::Within<int>{mov::app::TimedOut{}});
    CHECK_FALSE(waits.answer.isFinished());
    work.addResult(8);
    work.finish();
    CHECK(finished(waits.answer) == 8);
    CHECK(waits.within_bound.resultCount() == 1);
  }
  SECTION("cancelled work: both cancelled at once, not at the bound") {
    QPromise<int> work;
    work.start();
    auto waits = mov::app::bounded(work.future(), time, context, 5s);
    work.future().cancel();
    work.finish();
    REQUIRE(mov::test::drive_until(
        [&] { return waits.within_bound.isFinished(); }, 10s));
    CHECK(cancelled(waits.within_bound));
    CHECK(cancelled(waits.answer));
    CHECK(time.active_timers() == 0);
  }
  SECTION("the context's end cancels both") {
    QPromise<int> work;
    work.start();
    mov::app::Bounded<int> waits;
    {
      QObject short_lived;
      waits = mov::app::bounded(work.future(), time, short_lived, 5s);
    }
    CHECK(cancelled(waits.within_bound));
    CHECK(cancelled(waits.answer));
    CHECK(time.active_timers() == 0);
    work.addResult(1);
    work.finish();
    CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  }
  mov::test::flush_deferred_deletes();
  CHECK(context.children().isEmpty());
}

// ---- the startup's read of the USGS key -----------------------------------

namespace {

// The keys a load handed to its sink.
struct KeySink {
  std::vector<std::string> keys;
  [[nodiscard]] mov::app::UsgsKeySink sink() {
    return [this](const ApiKey& key) { keys.emplace_back(key.reveal()); };
  }
};

}  // namespace

TEST_CASE("load_usgs_key: the outcomes, and the key to the sink",
          "[app][usgs_key]") {
  using mov::app::UsgsKeyAbsent;
  using mov::app::UsgsKeyFailed;
  using mov::app::UsgsKeyFound;
  using mov::app::UsgsKeyUnusable;
  mov::test::ManualTime time{start};
  QObject context;
  KeySink sink;
  const auto load = [&](const SecretStore& store) {
    return finished(
        mov::app::load_usgs_key(store, time, context, 5s, sink.sink()).ended);
  };

  const Fixture working{Mode::working};
  const auto absent = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyAbsent>(absent));
  CHECK(std::get<UsgsKeyAbsent>(absent).storage == SecretStorage::keychain);
  CHECK_FALSE(mov::app::usgs_key_of(absent));
  CHECK(sink.keys.empty());

  REQUIRE(finished(working.store.write_usgs_key(key("k3y-for-tests"))));
  const auto found = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyFound>(found));
  CHECK(std::get<UsgsKeyFound>(found).storage == SecretStorage::keychain);
  CHECK(mov::app::usgs_key_of(found) == key("k3y-for-tests"));
  // In time, the sink had the key when the step ended.
  CHECK(sink.keys == std::vector<std::string>{"k3y-for-tests"});

  working.keychain->put(usgs_account, secret("not a key"));
  const auto unusable = load(working.store);
  REQUIRE(std::holds_alternative<UsgsKeyUnusable>(unusable));
  CHECK(std::get<UsgsKeyUnusable>(unusable).storage == SecretStorage::keychain);
  CHECK_FALSE(mov::app::usgs_key_of(unusable));

  const Fixture refused{Mode::refused};
  const auto failed = load(refused.store);
  REQUIRE(std::holds_alternative<UsgsKeyFailed>(failed));
  CHECK(std::holds_alternative<KeychainRefused>(
      std::get<UsgsKeyFailed>(failed).error));
  CHECK(sink.keys.size() == 1);
  // No timer is left running.
  CHECK(time.active_timers() == 0);
}

TEST_CASE(
    "load_usgs_key: a slow keychain ends the step at the bound; its "
    "late key still reaches the Network (D95)",
    "[app][usgs_key][timeout]") {
  mov::test::ManualTime time{start};
  QObject context;
  const Fixture f{Mode::hang};
  auto fake = mov::test::providers::fake_network(
      [](const mov::providers::HttpRequest&) {
        return mov::test::providers::FakeResponse{
            .what =
                mov::test::providers::FakeAnswer{.status = 404, .body = "{}"}};
      });
  mov::providers::Network& network = *fake.network;

  // The wiring of G6's CatalogStartup (usgs_key.hpp).
  auto load = mov::app::load_usgs_key(
      f.store, time, context, 5s,
      [&network](ApiKey k) { network.set_usgs_key(std::move(k)); });
  REQUIRE(mov::test::drive_until([&] { return f.keychain->held() == 1; }, 10s));
  CHECK(load.control.stage() == SecretTaskStage::running);
  time.advance(4999ms);
  CHECK_FALSE(load.ended.isFinished());
  time.advance(1ms);
  REQUIRE(mov::test::drive_until([&] { return load.ended.isFinished(); }, 10s));
  CHECK(
      std::holds_alternative<mov::app::UsgsKeyTimedOut>(finished(load.ended)));
  CHECK_FALSE(load.answer.isFinished());
  CHECK(time.active_timers() == 0);

  // The keychain answers after the bound: the key is applied then.
  f.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::ok,
                                         .secret = secret("k3y-late")});
  const auto late = finished(load.answer);
  CHECK(mov::app::usgs_key_of(late) == key("k3y-late"));
  CHECK(load.ended.resultCount() == 1);
  mov::providers::UsgsProvider usgs{network};
  REQUIRE(mov::test::providers::finish(
      usgs.series(mov::test::providers::station<mov::core::provider::Usgs>(
          "USGS-01646500"))));
  REQUIRE(fake.log->requests.size() == 1);
  CHECK(revealed(fake.log->requests.front().api_key) == "k3y-late");
  mov::test::flush_deferred_deletes();
  CHECK(context.children().isEmpty());
}

TEST_CASE("load_usgs_key: stopped, or its context gone: cancelled at once",
          "[app][usgs_key]") {
  mov::test::ManualTime time{start};
  const Fixture f{Mode::hang};
  KeySink sink;
  SECTION("stopped") {
    QObject context;
    auto load =
        mov::app::load_usgs_key(f.store, time, context, 5s, sink.sink());
    load.control.cancel();
    REQUIRE(
        mov::test::drive_until([&] { return load.ended.isFinished(); }, 10s));
    CHECK(cancelled(load.ended));
    CHECK(cancelled(load.answer));
    CHECK(time.active_timers() == 0);
  }
  SECTION("its context gone") {
    mov::app::UsgsKeyLoad load;
    {
      QObject context;
      load = mov::app::load_usgs_key(f.store, time, context, 5s, sink.sink());
      REQUIRE(
          mov::test::drive_until([&] { return f.keychain->held() == 1; }, 10s));
    }
    CHECK(cancelled(load.ended));
    CHECK(cancelled(load.answer));
    CHECK(time.active_timers() == 0);
  }
  // The held job answers with a key, which goes nowhere now; and the queue
  // goes on (it is the process's: a job left running would hold every later
  // test's).
  f.keychain->set_mode(Mode::working);
  f.keychain->answer_held(KeychainAnswer{.status = KeychainStatus::ok,
                                         .secret = secret("k3y-dropped")});
  CHECK(finished(f.store.remove_usgs_key()).has_value());
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  CHECK(sink.keys.empty());
}

TEST_CASE("No secret reaches a log (PD §8)", "[app][secret_store][logs]") {
  const mov::test::MessageCapture capture;
  {
    const Fixture file{Mode::unavailable};
    const Fixture keychain{Mode::working};
    const Fixture refused{Mode::refused};
    for (const Fixture* f : {&file, &keychain, &refused}) {
      const bool works = f != &refused;
      const auto written = finished(f->store.write_usgs_key(key("k3y-logged")));
      CHECK(written.has_value() == works);
      const auto read = finished(f->store.read_usgs_key());
      CHECK(read.has_value() == works);
      mov::test::ManualTime time{start};
      QObject context;
      KeySink sink;
      const auto ended = finished(
          mov::app::load_usgs_key(f->store, time, context, 5s, sink.sink())
              .ended);
      CHECK(mov::app::usgs_key_of(ended).has_value() == works);
      CHECK(sink.keys.size() == (works ? 1U : 0U));
      const auto removed = finished(f->store.remove_usgs_key());
      CHECK(removed.has_value() == works);
    }
  }
  CHECK_FALSE(capture.any_contains("k3y-logged"));
}
