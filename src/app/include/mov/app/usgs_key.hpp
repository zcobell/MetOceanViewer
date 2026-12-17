// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The startup's read of the USGS API key (docs/gui-design.md §4.5, §4.12):
// from the SecretStore, bounded in time, to Network::set_usgs_key.

#include <QFuture>
#include <QObject>
#include <chrono>
#include <optional>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

/// A key, and where it was kept.
struct UsgsKeyFound {
  providers::ApiKey key;
  SecretStorage storage;
};
/// No key is stored; `storage` is where one would be kept.
struct UsgsKeyAbsent {
  SecretStorage storage;
};
/// A stored text that is not a key (ApiKey::make refused it). It is not
/// deleted: the Settings page shows the problem and the user replaces it.
struct UsgsKeyUnusable {
  providers::ApiKeyError error;
  SecretStorage storage;
};
/// The store failed.
struct UsgsKeyFailed {
  SecretError error;
};
/// The store did not answer within the bound (a wallet waiting to be
/// unlocked, a keychain prompt nobody answered). Its late answer is dropped.
struct UsgsKeyTimedOut {};

/// What the startup's read gave: the "key, none or timed out" of §4.5, with
/// the reasons the Settings page shows.
using UsgsKeyOutcome =
    std::variant<UsgsKeyFound, UsgsKeyAbsent, UsgsKeyUnusable, UsgsKeyFailed,
                 UsgsKeyTimedOut>;

/// The key to hand to Network::set_usgs_key: the found one, else none.
[[nodiscard]] std::optional<providers::ApiKey> usgs_key_of(
    const UsgsKeyOutcome& outcome);

/// Reads the USGS key from `store`, giving up after `bound` (5 s at
/// startup). Call it on `context`'s thread, the GUI thread; the future
/// finishes there, once: with the store's answer, or UsgsKeyTimedOut when a
/// timer of `timers` fires first. Consume it with then(context, f). If
/// `context` is destroyed first the future finishes cancelled.
[[nodiscard]] QFuture<UsgsKeyOutcome> load_usgs_key(
    const SecretStore& store, TimerSource& timers, QObject& context,
    std::chrono::milliseconds bound);

}  // namespace mov::app
