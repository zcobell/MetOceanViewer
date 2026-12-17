// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How the QtKeychain backend reads QtKeychain's error codes (qt_keychain.cpp).
// Here, not in a public header, because it names QtKeychain's types: only
// mov_app and its tests see QtKeychain.

#include <qt6keychain/keychain.h>

#include "mov/app/keychain.hpp"

namespace mov::app::detail {

/// The status of a finished job's error (docs/gui-design.md §4.12):
/// NoBackendAvailable, NotImplemented and OtherError are unavailable (a
/// Linux session without a Secret Service fails with OtherError), so the
/// store falls back to its file; the two access-denied codes are refused;
/// CouldNotDeleteEntry is failed.
[[nodiscard]] KeychainStatus keychain_status(QKeychain::Error error) noexcept;

}  // namespace mov::app::detail
