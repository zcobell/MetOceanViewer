// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <functional>

#include "mov/providers/api_key.hpp"
#include "mov/providers/network.hpp"

/// The USGS API key's way into the Network (docs/gui-design.md §4.5 step 2,
/// §4.11; decision 95): a key arrives whenever it is found (at startup,
/// late, or from Settings) and goes through one sink.
namespace mov::app {

/// Takes a USGS key: calls Network::set_usgs_key and logs that a key was
/// set (never the key). GUI thread.
using UsgsKeySink = std::function<void(providers::ApiKey key)>;

/// The startup's key step (the seam W-K's load_usgs_key plugs into): starts
/// reading the stored key and returns a future that finishes when the step
/// has ended, within the step's own bound, whether a key was found, none
/// was stored, the read failed or the bound passed. A future that finishes
/// cancelled or with an exception ends the step too, as "no key". A key
/// found goes to `on_key`, on the GUI thread, whenever it is found: before
/// the step ends, or after (a keychain that answers late). The call itself
/// must not block: it starts the read and returns.
///
/// W-K's loader plugs in as the composition's step, which holds the
/// UsgsKeyLoad (its `control`) for the session; the startup does not use
/// its `answer`:
///
///     [&](UsgsKeySink on_key) {
///       load = load_usgs_key(store, timers, context, bound, std::move(on_key));
///       return load.ended;
///     }
using UsgsKeyStep = std::function<QFuture<void>(UsgsKeySink on_key)>;

/// The sink of `network`, which outlives it.
[[nodiscard]] UsgsKeySink usgs_key_sink(providers::Network& network);

/// The key step until the keychain joins the services (W-K): no key, and
/// the step ends at once.
[[nodiscard]] QFuture<void> no_usgs_key(const UsgsKeySink& on_key);

}  // namespace mov::app
