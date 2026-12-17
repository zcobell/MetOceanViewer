// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The app's secrets, the USGS API key and the Mapbox token
// (docs/gui-design.md §4.12, docs/providers-design.md §8, decision 35): in
// the platform's keychain wherever one works, else in a file of the app's
// local data that only the user may read.

#include <QFuture>
#include <QString>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/app/keychain.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"

namespace mov::app {

enum class SecretName : std::uint8_t {
  usgs_api_key,
  mapbox_token,
};

/// The secret's keychain account and the name of its fallback file:
/// "usgs-api-key", "mapbox-token".
[[nodiscard]] std::string_view account_name(SecretName name) noexcept;

/// Where a secret is kept. The Settings page says which (PD §8).
enum class SecretStorage : std::uint8_t {
  keychain,
  file,  ///< plain text in the fallback directory, owner-only
};

/// The keychain refused: locked, or the user said no. Nothing was written
/// to the file instead.
struct KeychainRefused {
  std::string detail;  ///< the backend's message, for the log
  friend bool operator==(const KeychainRefused&,
                         const KeychainRefused&) = default;
};

/// The keychain could not delete the entry.
struct KeychainFailed {
  std::string detail;  ///< the backend's message, for the log
  friend bool operator==(const KeychainFailed&,
                         const KeychainFailed&) = default;
};

/// Why an operation failed: the keychain's refusal or failure, the fallback
/// file's read (a file others may read is refused, as the CLI's key file),
/// or its write, removal or directory.
using SecretError = std::variant<KeychainRefused, KeychainFailed,
                                 io::KeyFileError, io::FileError>;

struct SecretRead {
  /// None when nothing is stored.
  std::optional<Secret> secret;
  /// Where it was found; with none, where a write would keep it.
  SecretStorage storage;
};

struct SecretStoreOptions {
  /// The keychain: make_system_keychain(...) in the application. None is
  /// make_no_keychain(): the fallback files only.
  std::shared_ptr<Keychain> keychain;
  /// The fallback files' directory, made on the first write.
  std::filesystem::path fallback_dir;
};

/// The application's: the platform keychain, service
/// "io.github.zcobell.metoceanviewer", and the fallback files in
/// QStandardPaths::AppLocalDataLocation (set the application's name first).
[[nodiscard]] SecretStoreOptions application_secret_store_options();

/// Reads, writes and removes the secrets. Each operation runs on the
/// keychain thread (mov/app/detail/keychain_thread.hpp), never blocking the
/// caller, and finishes its future there: consume it with
/// then(context, f). A future finishes cancelled, with no value, when the
/// QCoreApplication is being destroyed. A keychain that waits for the user
/// (a wallet to unlock) holds its future, and every later operation, as
/// long as it waits: callers bound the wait (load_usgs_key).
///
/// The policy (decision 35):
/// - read: the keychain's entry; if it has none, or no keychain works, the
///   fallback file's. A refusal is an error and the file is not read.
/// - write: the keychain, and then the fallback file is removed (no plain
///   copy stays behind); if no keychain works, the fallback file. A
///   refusal is an error and nothing is written.
/// - remove: both, the file even when the keychain refused.
/// "No keychain works" is a status of unavailable: QtKeychain's
/// NoBackendAvailable, NotImplemented and OtherError (Linux without a
/// Secret Service reports OtherError).
///
/// Copyable: copies share the keychain and the directory. Operations never
/// touch the store after they start, so it may go before they finish.
class SecretStore {
 public:
  explicit SecretStore(SecretStoreOptions options);

  [[nodiscard]] QFuture<std::expected<SecretRead, SecretError>> read(
      SecretName name) const;
  [[nodiscard]] QFuture<std::expected<SecretStorage, SecretError>> write(
      SecretName name, Secret secret) const;
  [[nodiscard]] QFuture<std::expected<void, SecretError>> remove(
      SecretName name) const;

  /// The fallback file of `name`.
  [[nodiscard]] std::filesystem::path fallback_path(SecretName name) const;

 private:
  struct Shared;
  std::shared_ptr<const Shared> shared_;
};

}  // namespace mov::app
