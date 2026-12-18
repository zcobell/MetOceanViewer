// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The keychain thread's stop (mov/app/detail/keychain_thread.hpp), which
// runs when the QCoreApplication is destroyed: its own executable with its
// own main, since a process stops the thread once. Two runs
// (tests/app/CMakeLists.txt):
//   (no argument) a job the keychain never answers, and one queued behind
//       it: the drain bound passes, the thread joins, both futures finish
//       cancelled, and the queued job never reaches the keychain;
//   "blocked" a job blocking the keychain thread inside its call: the join
//       bound passes, the thread is left running with a warning, and both
//       futures finish cancelled; once the call returns the thread ends.
// Then, in both, a later operation finishes cancelled at once. Exits 0 when
// every check holds.

#include <QCoreApplication>
#include <QFuture>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <print>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fake_keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

using namespace std::chrono_literals;
using mov::test::FakeKeychainState;

namespace {

int failures = 0;

void check(bool holds, const char* what) {
  if (not holds) {
    ++failures;
    std::println(stderr, "FAILED: {}", what);
  }
}

template <class T>
bool cancelled(const QFuture<T>& future) {
  return future.isFinished() and future.isCanceled();
}

mov::providers::ApiKey key(std::string_view text) {
  auto made = mov::providers::ApiKey::make(text);
  if (not made) {
    throw std::invalid_argument{"not a key"};
  }
  return *std::move(made);
}

int run(int argc, char** argv) {
  const bool blocked = argc > 1 and std::string_view{argv[1]} == "blocked";
  const mov::test::ScratchDir dir;
  auto keychain = std::make_shared<FakeKeychainState>(
      blocked ? FakeKeychainState::Mode::working
              : FakeKeychainState::Mode::hang);
  const mov::app::SecretStore store{
      {.keychain = std::make_unique<mov::test::FakeKeychain>(keychain),
       .fallback_dir = dir / "data"}};

  // No QCoreApplication: nothing is queued.
  check(cancelled(store.read_usgs_key().result),
        "an operation before the QCoreApplication is cancelled");

  mov::app::detail::set_keychain_stop_bounds(300ms, 300ms);
  const mov::test::MessageCapture capture;
  QFuture<mov::app::SecretStore::UsgsKeyRead> first;
  QFuture<mov::app::SecretStore::Write> second;
  {
    const QCoreApplication app{argc, argv};
    if (blocked) {
      keychain->block_next();
    }
    first = store.read_usgs_key().result;
    second = store.write_usgs_key(key("k3y")).result;
    check(mov::test::drive_until(
              [&] {
                return blocked ? keychain->blocking() : keychain->held() == 1;
              },
              10s),
          "the first job reached the keychain");
    check(not first.isFinished() and not second.isFinished(),
          "both operations wait");
  }  // ~QCoreApplication stops the keychain thread.

  check(cancelled(first), "the running operation is cancelled");
  check(cancelled(second), "the queued operation is cancelled");
  check(cancelled(store.remove_usgs_key().result),
        "an operation after the stop is cancelled");
  check(capture.any_contains("left running") == blocked and
            (blocked or not mov::app::detail::keychain_thread_left_running()),
        "a thread inside a keychain call is left running, with a warning");

  if (blocked) {
    check(mov::app::detail::keychain_thread_left_running(),
          "the thread is left running");
    // The call returns; the thread drops its answer and ends (before main
    // returns: static destruction must not race it).
    keychain->unblock();
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (mov::app::detail::keychain_thread_left_running() and
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }
    check(keychain->returned_from_block(), "the blocked call returned");
    check(not mov::app::detail::keychain_thread_left_running(),
          "the thread ended once the call returned");
  } else {
    // The host is gone: an answer now reaches nothing.
    keychain->answer_held(mov::app::detail::KeychainAnswer{
        .status = mov::app::detail::KeychainStatus::not_found});
  }
  check(keychain->calls() == std::vector<std::string>{"read"},
        "the queued job never reached the keychain");
  check(not std::filesystem::exists(dir / "data"), "no file was written");

  if (failures == 0) {
    std::println("keychain_teardown: all checks hold");
  }
  return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[]) {
  try {
    return run(argc, argv);
  } catch (const std::exception& error) {
    // fputs, not println: nothing in the handler may throw.
    std::fputs("keychain_teardown: ", stderr);
    std::fputs(error.what(), stderr);
    std::fputs("\n", stderr);
  } catch (...) {
    std::fputs("keychain_teardown: unknown exception\n", stderr);
  }
  return 1;
}
