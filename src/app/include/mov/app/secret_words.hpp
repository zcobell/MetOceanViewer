// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Settings page's words about a stored secret (docs/gui-design.md
// §4.12): where it is kept, and why an operation on it failed, in plain
// sentences. UsgsKeySetting's key and MapboxSetting's token share them.

#include <QString>
#include <QStringView>

#include "mov/app/secret_store.hpp"

namespace mov::app {

/// "the system keychain", or the owner-only file's description.
[[nodiscard]] QString secret_place(SecretStorage storage);

/// Why the keychain or the fallback file let an operation on the secret
/// down, in a sentence; `noun` names the secret ("key", "token").
[[nodiscard]] QString secret_failure(const SecretReadError& error,
                                     QStringView noun);
[[nodiscard]] QString secret_failure(const SecretWriteError& error,
                                     QStringView noun);
[[nodiscard]] QString secret_failure(const SecretRemoveError& error,
                                     QStringView noun);

}  // namespace mov::app
