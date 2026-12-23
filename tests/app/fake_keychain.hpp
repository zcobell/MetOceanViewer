// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A keychain in memory for SecretStore's tests (test_secret_store.cpp,
// keychain_teardown.cpp). The store owns the FakeKeychain; the test keeps
// its FakeKeychainState, which the keychain thread and the test share under
// a mutex.

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "mov/app/detail/keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"

namespace mov::test {

class FakeKeychainState {
 public:
  using KeychainAnswer = mov::app::detail::KeychainAnswer;
  using KeychainStatus = mov::app::detail::KeychainStatus;
  using Done = mov::app::detail::Keychain::Done;
  using Secret = mov::app::detail::Secret;

  /// How every call answers: `working` keeps entries; the others answer
  /// with that status, or (hang) not until answer_held(), or (throws) not
  /// at all: the call throws, and the store cancels the operation.
  enum class Mode : std::uint8_t {
    working,
    unavailable,
    refused,
    failed,
    hang,
    throws,
  };

  explicit FakeKeychainState(Mode mode) : mode_{mode} {}

  void set_mode(Mode mode) {
    const std::lock_guard lock{mutex_};
    mode_ = mode;
  }
  void put(const QString& account, Secret secret) {
    const std::lock_guard lock{mutex_};
    entries_.insert_or_assign(account, std::move(secret));
  }
  [[nodiscard]] std::optional<Secret> entry(const QString& account) const {
    const std::lock_guard lock{mutex_};
    const auto found = entries_.find(account);
    return found == entries_.end() ? std::nullopt
                                   : std::optional{found->second};
  }
  /// The calls so far, in order: "read", "write", "remove".
  [[nodiscard]] std::vector<std::string> calls() const {
    const std::lock_guard lock{mutex_};
    return calls_;
  }
  [[nodiscard]] std::size_t call_count() const { return calls().size(); }
  [[nodiscard]] bool all_on_keychain_thread() const {
    const std::lock_guard lock{mutex_};
    return std::ranges::all_of(on_keychain_thread_, [](bool b) { return b; });
  }

  /// The next call blocks the keychain thread, spinning inside the call,
  /// until unblock(); then it answers as its mode says.
  void block_next() { block_next_.store(true); }
  [[nodiscard]] bool blocking() const { return blocking_.load(); }
  [[nodiscard]] bool returned_from_block() const {
    return returned_from_block_.load();
  }
  void unblock() { release_.store(true); }

  /// Answers the held calls with `answer`, on the keychain thread (posted to
  /// the host each call was made with), as a backend answers. A call whose
  /// host is gone (the keychain thread stopped) is dropped.
  void answer_held(const KeychainAnswer& answer) {
    std::vector<Held> held;
    {
      const std::lock_guard lock{mutex_};
      held.swap(held_);
    }
    for (Held& h : held) {
      if (h.host) {
        QMetaObject::invokeMethod(
            h.host.data(), [done = std::move(h.done), answer] { done(answer); },
            Qt::QueuedConnection);
      }
    }
  }
  [[nodiscard]] std::size_t held() const {
    const std::lock_guard lock{mutex_};
    return held_.size();
  }

  // The keychain's side: one call.
  template <class Working>
  void call(const char* what, QObject& host, Done done, Working working) {
    {
      const std::lock_guard lock{mutex_};
      calls_.emplace_back(what);
      on_keychain_thread_.push_back(mov::app::detail::on_keychain_thread());
    }
    if (block_next_.exchange(false)) {
      blocking_.store(true);
      while (not release_.load()) {
        std::this_thread::yield();
      }
      blocking_.store(false);
      returned_from_block_.store(true);
    }
    KeychainAnswer reply{.status = KeychainStatus::ok};
    {
      const std::lock_guard lock{mutex_};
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
                   .detail = "the keychain broke"};
          break;
        case Mode::hang:
          held_.push_back(Held{.host = &host, .done = std::move(done)});
          return;
        case Mode::throws:
          throw std::runtime_error{"the keychain threw"};
      }
    }
    done(std::move(reply));
  }

 private:
  struct Held {
    QPointer<QObject> host;
    Done done;
  };

  mutable std::mutex mutex_;
  Mode mode_;                             // guarded by mutex_
  std::map<QString, Secret> entries_;     // guarded by mutex_
  std::vector<std::string> calls_;        // guarded by mutex_
  std::vector<bool> on_keychain_thread_;  // guarded by mutex_
  std::vector<Held> held_;                // guarded by mutex_
  std::atomic<bool> block_next_{false};
  std::atomic<bool> blocking_{false};
  std::atomic<bool> release_{false};
  std::atomic<bool> returned_from_block_{false};
};

class FakeKeychain final : public mov::app::detail::Keychain {
 public:
  using KeychainAnswer = mov::app::detail::KeychainAnswer;
  using KeychainStatus = mov::app::detail::KeychainStatus;
  using Secret = mov::app::detail::Secret;
  using Entries = std::map<QString, Secret>;

  explicit FakeKeychain(std::shared_ptr<FakeKeychainState> state)
      : state_{std::move(state)} {}

  void read(QObject& host, const QString& account, Done done) override {
    state_->call("read", host, std::move(done), [&](Entries& entries) {
      const auto found = entries.find(account);
      if (found == entries.end()) {
        return KeychainAnswer{.status = KeychainStatus::not_found};
      }
      return KeychainAnswer{.status = KeychainStatus::ok,
                            .secret = found->second};
    });
  }
  void write(QObject& host, const QString& account, const Secret& secret,
             Done done) override {
    state_->call("write", host, std::move(done), [&](Entries& entries) {
      entries.insert_or_assign(account, secret);
      return KeychainAnswer{.status = KeychainStatus::ok};
    });
  }
  void remove(QObject& host, const QString& account, Done done) override {
    state_->call("remove", host, std::move(done), [&](Entries& entries) {
      return KeychainAnswer{.status = entries.erase(account) == 1
                                          ? KeychainStatus::ok
                                          : KeychainStatus::not_found};
    });
  }

 private:
  std::shared_ptr<FakeKeychainState> state_;
};

}  // namespace mov::test
