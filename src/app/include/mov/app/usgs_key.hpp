// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The USGS API key's way into the Network at startup (docs/gui-design.md
// §4.5 step 2, §4.12; decision 95). The other way is the Settings page's
// Save and Remove (UsgsKeySetting, usgs_key_setting.hpp), which make their
// own bounded read with load_usgs_key and set the Network's key after a
// write:
//
//   SecretStore --load_usgs_key--> UsgsKeySink --> Network::set_usgs_key
//                     |
//                     +-- ended --> CatalogStartup's gate (UsgsKeyStep)
//
// At startup CatalogStartup runs its key step (UsgsKeyStep), which the
// composition makes with stored_usgs_key: it starts load_usgs_key on the
// SecretStore, bounded by startup_usgs_key_bound, and hands back the load's
// `ended`, the gate's last wait. A key the read finds goes to the sink
// (usgs_key_sink: set_usgs_key, logged) whenever it is found: before the
// gate, or after it, from a keychain that answers late. The startup never
// holds the key, and nothing waits longer than the bound for it.

#include <QFuture>
#include <QObject>
#include <chrono>
#include <functional>
#include <optional>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/network.hpp"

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
/// deleted: the Settings page's own read finds it too, and the user
/// replaces it there.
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
/// reasons; UsgsKeySetting shows those of its own read.
using UsgsKeyOutcome =
    std::variant<UsgsKeyFound, UsgsKeyAbsent, UsgsKeyUnusable, UsgsKeyFailed,
                 UsgsKeyTimedOut>;

/// The key in an outcome: the found one, else none.
[[nodiscard]] std::optional<providers::ApiKey> usgs_key_of(
    const UsgsKeyOutcome& outcome);

/// Where a key goes, on the GUI thread, whenever it is found.
using UsgsKeySink = std::function<void(providers::ApiKey)>;

/// The sink of `network`, which outlives it: calls Network::set_usgs_key
/// and logs that a key was set (never the key).
[[nodiscard]] UsgsKeySink usgs_key_sink(providers::Network& network);

/// The startup's read.
struct UsgsKeyLoad {
  /// The key step's end: finishes once, at the answer (any outcome but
  /// UsgsKeyTimedOut) or at the bound (UsgsKeyTimedOut), whichever comes
  /// first. The startup waits for this and nothing longer.
  QFuture<UsgsKeyOutcome> ended;
  /// The read's answer, whenever it comes (never UsgsKeyTimedOut).
  QFuture<UsgsKeyOutcome> answer;
  /// The read's control: its stage ("waiting behind another keychain job")
  /// and its cancellation.
  SecretControl control;
};

/// Reads the USGS key from `store`, bounded by `bound`, on `context`'s
/// thread (the GUI thread), which must be the calling thread (qFatal
/// otherwise; mov/app/within.hpp). When a key is found, in time or after
/// the bound (decision 95), `on_key` gets it, once, on that thread; in
/// time, before `ended` finishes. Cancelling `control`, or destroying
/// `context`, finishes both futures cancelled at once; `on_key` is not
/// called after.
[[nodiscard]] UsgsKeyLoad load_usgs_key(const SecretStore& store,
                                        TimerSource& timers, QObject& context,
                                        std::chrono::milliseconds bound,
                                        UsgsKeySink on_key);

/// How long the startup waits for the key before it goes online.
inline constexpr std::chrono::milliseconds startup_usgs_key_bound{5'000};

/// CatalogStartup's key step: starts the read, gives it `on_key`, and
/// returns a future that finishes when the step has ended, within the
/// step's own bound. A future that finishes cancelled or with an exception
/// ends the step too, as "no key". The call must not block: it starts the
/// read and returns.
using UsgsKeyStep = std::function<QFuture<void>(UsgsKeySink on_key)>;

/// The key step over `store`: load_usgs_key bounded by
/// startup_usgs_key_bound, its UsgsKeyLoad put in `load` (the composition
/// holds it for the session, so a late answer still reaches the sink), its
/// `ended` returned. `store`, `timers`, `context` and `load`
/// outlive the step.
[[nodiscard]] UsgsKeyStep stored_usgs_key(const SecretStore& store,
                                          TimerSource& timers, QObject& context,
                                          std::optional<UsgsKeyLoad>& load);

/// The key step with no store (the tests, and a composition without
/// secrets): no key, and the step ends at once.
[[nodiscard]] QFuture<void> no_usgs_key(const UsgsKeySink& on_key);

}  // namespace mov::app
