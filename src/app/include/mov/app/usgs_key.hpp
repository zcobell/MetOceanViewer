// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The startup's read of the USGS API key (docs/gui-design.md §4.5, §4.12,
// decision 95): from the SecretStore, bounded in time, to a key sink
// (Network::set_usgs_key).

#include <QFuture>
#include <QObject>
#include <chrono>
#include <functional>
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
/// A stored text that is not a key (StoredSecretInvalid). It is not
/// deleted: the Settings page shows the problem and the user replaces it.
struct UsgsKeyUnusable {
  SecretStorage storage;
};
/// The store failed (keychain or fallback file).
struct UsgsKeyFailed {
  SecretReadError error;
};
/// The store did not answer within the bound (a wallet waiting to be
/// unlocked, a keychain prompt nobody answered, a queue behind such a job).
/// The read goes on: its answer still comes, as UsgsKeyLoad::answer, and a
/// key found then still goes to the key sink (decision 95).
struct UsgsKeyTimedOut {};

/// What the read gave, the "key, none or timed out" of §4.5 with the
/// reasons the Settings page shows.
using UsgsKeyOutcome =
    std::variant<UsgsKeyFound, UsgsKeyAbsent, UsgsKeyUnusable, UsgsKeyFailed,
                 UsgsKeyTimedOut>;

/// The key in an outcome: the found one, else none.
[[nodiscard]] std::optional<providers::ApiKey> usgs_key_of(
    const UsgsKeyOutcome& outcome);

/// Where a key goes (Network::set_usgs_key).
using UsgsKeySink = std::function<void(providers::ApiKey)>;

/// The startup's read.
struct UsgsKeyLoad {
  /// The key step's end: finishes once, at the answer (any outcome but
  /// UsgsKeyTimedOut) or at the bound (UsgsKeyTimedOut), whichever comes
  /// first. The startup waits for this and nothing longer.
  QFuture<UsgsKeyOutcome> ended;
  /// The read's answer, whenever it comes (never UsgsKeyTimedOut): what
  /// the Settings page shows after a timeout.
  QFuture<UsgsKeyOutcome> answer;
  /// The read's control: its stage ("waiting behind another keychain job")
  /// and its cancellation.
  SecretControl control;
};

/// Reads the USGS key from `store`, bounded by `bound` (5 s at startup), on
/// `context`'s thread (the GUI thread), which must be the calling thread
/// (qFatal otherwise; mov/app/within.hpp). When a key is found, in time or
/// after the bound (decision 95), `on_key` gets it, once, on that thread;
/// in time, before `ended` finishes. G6's CatalogStartup takes `on_key`
/// (set_usgs_key) and waits for `ended`:
///
///     auto load = load_usgs_key(store, timers, context, 5s,
///         [&network](providers::ApiKey key) {
///           network.set_usgs_key(std::move(key));
///         });
///     // whenAll(..., load.ended): the key step is over, with a key or not.
///
/// Cancelling `control`, or destroying `context`, finishes both futures
/// cancelled at once; `on_key` is not called after.
[[nodiscard]] UsgsKeyLoad load_usgs_key(const SecretStore& store,
                                        TimerSource& timers, QObject& context,
                                        std::chrono::milliseconds bound,
                                        UsgsKeySink on_key);

}  // namespace mov::app
