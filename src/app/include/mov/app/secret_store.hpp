// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The app's secrets, the USGS API key and the Mapbox token
// (docs/gui-design.md §4.12, docs/providers-design.md §8, decisions 35 and
// 94): in the platform's keychain, or, only where no keychain backend
// exists, in a file of the app's local data that only the user may read.

#include <QFuture>
#include <QString>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "mov/app/detail/keychain.hpp"
#include "mov/app/mapbox_token.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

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

/// The keychain answered with an error, or (decision 94) stopped answering
/// after it had answered in this process. Nothing was written to the file
/// instead; the user can retry.
struct KeychainFailed {
  std::string detail;  ///< the backend's message, for the log
  friend bool operator==(const KeychainFailed&,
                         const KeychainFailed&) = default;
};

/// What is stored is not a valid USGS key or Mapbox token (written by
/// something else, or edited by hand).
struct StoredSecretInvalid {
  SecretStorage storage;
  friend bool operator==(const StoredSecretInvalid&,
                         const StoredSecretInvalid&) = default;
};

/// No keychain backend exists and there is no usable fallback directory
/// (QStandardPaths gave none, or a relative one).
struct NoFallbackDirectory {
  friend bool operator==(const NoFallbackDirectory&,
                         const NoFallbackDirectory&) = default;
};

/// Why a read failed: the keychain, the fallback file's checks
/// (io::read_key_file: a file others may read or write is refused, as the
/// CLI's), or the value stored.
using SecretReadError = std::variant<KeychainRefused, KeychainFailed,
                                     io::KeyFileError, StoredSecretInvalid>;
/// Why a write failed: the keychain, or the fallback file's write.
using SecretWriteError = std::variant<KeychainRefused, KeychainFailed,
                                      io::FileError, NoFallbackDirectory>;
/// Why a removal failed: the keychain (the file is removed even so), or
/// the file's removal.
using SecretRemoveError =
    std::variant<KeychainRefused, KeychainFailed, io::FileError>;

/// What a read found.
template <class T>
struct StoredSecret {
  /// None when nothing is stored.
  std::optional<T> value;
  /// Where it was found; with none, where a write would keep it.
  SecretStorage storage;
  /// The keychain holds the secret, but a plain-text copy from a time
  /// without one is still there: its removal failed.
  std::optional<io::FileError> plain_copy_left = std::nullopt;
};

/// A write that succeeded, with what it could not do.
struct SecretWritten {
  SecretStorage storage;
  /// Written to the keychain, but the old plain-text copy could not be
  /// removed.
  std::optional<io::FileError> plain_copy_left = std::nullopt;
  /// Written to the file, but its directory's fsync failed: the rename may
  /// not survive a crash.
  std::optional<io::FileError> not_durable = std::nullopt;
  friend bool operator==(const SecretWritten&, const SecretWritten&) = default;
};

/// Where an operation is: waiting behind another keychain job (the Settings
/// page says so), its job running, or over.
enum class SecretTaskStage : std::uint8_t { queued, running, done };

namespace detail {
class SecretTaskState;
}  // namespace detail

/// An operation's control: its stage, and its cancellation. A default one
/// controls nothing.
class SecretControl {
 public:
  SecretControl() noexcept = default;
  /// The store's: an operation's state (opaque).
  explicit SecretControl(std::shared_ptr<detail::SecretTaskState> state)
      : state_{std::move(state)} {}

  /// Finishes the operation's future cancelled, now. A task still queued
  /// does not run; a job already started runs on (a started keychain job
  /// is never deleted), and its answer is dropped: a write stopped then may
  /// still have reached the keychain. Any thread.
  void cancel() const noexcept;
  [[nodiscard]] SecretTaskStage stage() const noexcept;

 private:
  std::shared_ptr<detail::SecretTaskState> state_;
};

/// An operation: its future and its control. The future finishes on the
/// keychain thread (or, cancelled, on the thread that cancels): consume it
/// with then(context, f).
template <class T>
struct SecretTask {
  QFuture<T> result;
  SecretControl control;
};

struct SecretStoreOptions {
  /// Must be set.
  std::unique_ptr<detail::Keychain> keychain;
  /// The fallback files' directory, made on the first write. None: there
  /// is no usable one, and a write that would fall back fails
  /// (NoFallbackDirectory).
  std::optional<std::filesystem::path> fallback_dir;

  /// The application's: the platform keychain, service
  /// "io.github.zcobell.metoceanviewer", and the fallback files in
  /// QStandardPaths::AppLocalDataLocation (set the application's name
  /// first); none if that is empty or relative.
  [[nodiscard]] static SecretStoreOptions for_user();
  /// The platform keychain, its entries under `service`, and the fallback
  /// files in `fallback_dir`: for_user() with the application's service;
  /// the keychain self-test's own service, which never touches the
  /// application's entries.
  [[nodiscard]] static SecretStoreOptions for_service(
      QString service, std::optional<std::filesystem::path> fallback_dir);
  /// No keychain: every secret in a file in `dir` (AppServicesOptions::
  /// in_directory: the render self-test, the tests).
  [[nodiscard]] static SecretStoreOptions files_only(std::filesystem::path dir);
};

/// Reads, writes and removes the secrets. Each operation returns at once:
/// it runs on the keychain thread (mov/app/detail/keychain_thread.hpp), one
/// at a time, in order, and finishes its future there. A future finishes
/// cancelled, with no value, when the operation is cancelled or the
/// QCoreApplication is being destroyed. A keychain that waits for the user
/// (a wallet to unlock) holds its operation, and every later one, as long
/// as it waits: callers bound their wait (bounded(), mov/app/within.hpp).
///
/// The policy (decisions 35 and 94; the table of docs/gui-design.md §4.12):
/// - The file is used only while no keychain backend exists, and never once
///   the keychain has answered (ok or not found) since this store was made.
///   Any other keychain error saves nothing and is reported.
/// - read: the keychain's entry. If it has none, a file left from a time
///   without a keychain; if a keychain entry and a file both exist, the
///   file is removed (StoredSecret::plain_copy_left when that fails).
/// - write: the keychain, then the plain-text copy is removed; with no
///   keychain backend, the file (io::write_key_file: 0600, atomic).
/// - remove: both; the file even when the keychain refused.
///
/// Writes take the typed value (ApiKey, MapboxToken: validated already);
/// reads return it, or StoredSecretInvalid. Copyable: copies share the
/// keychain, the directory and what the keychain has answered. Operations
/// never touch the store object after they start, so it may go before they
/// finish.
class SecretStore {
 public:
  /// The keychain must be set (qFatal otherwise).
  explicit SecretStore(SecretStoreOptions options);

  using UsgsKeyRead =
      std::expected<StoredSecret<providers::ApiKey>, SecretReadError>;
  using MapboxTokenRead =
      std::expected<StoredSecret<MapboxToken>, SecretReadError>;
  using Write = std::expected<SecretWritten, SecretWriteError>;
  using Remove = std::expected<void, SecretRemoveError>;

  [[nodiscard]] SecretTask<UsgsKeyRead> read_usgs_key() const;
  [[nodiscard]] SecretTask<Write> write_usgs_key(
      const providers::ApiKey& key) const;
  [[nodiscard]] SecretTask<Remove> remove_usgs_key() const;

  [[nodiscard]] SecretTask<MapboxTokenRead> read_mapbox_token() const;
  [[nodiscard]] SecretTask<Write> write_mapbox_token(
      const MapboxToken& token) const;
  [[nodiscard]] SecretTask<Remove> remove_mapbox_token() const;

  /// The fallback files' directory, if any: each file is named after its
  /// keychain account (detail::account_name).
  [[nodiscard]] const std::optional<std::filesystem::path>& fallback_dir()
      const noexcept;

  /// The state the copies and the operations share (opaque).
  struct Shared;

 private:
  std::shared_ptr<Shared> shared_;
};

}  // namespace mov::app
