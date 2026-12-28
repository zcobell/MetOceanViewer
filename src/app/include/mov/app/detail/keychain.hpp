// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The keychain behind SecretStore (docs/gui-design.md §4.12): the platform's,
// through QtKeychain, in the application; none (the fallback files only) for
// AppServicesOptions::in_directory; a fake in the tests. Reached only through
// SecretStore, which calls it on the keychain thread
// (mov/app/detail/keychain_thread.hpp).

#include <QObject>
#include <QString>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/io/key_file.hpp"

namespace mov::app::detail {

/// Which secret: its keychain account and its fallback file's name.
enum class SecretName : std::uint8_t {
  usgs_api_key,
  mapbox_token,
};

/// "usgs-api-key", "mapbox-token".
[[nodiscard]] constexpr std::string_view account_name(
    SecretName name) noexcept {
  switch (name) {
    case SecretName::usgs_api_key:
      return "usgs-api-key";
    case SecretName::mapbox_token:
      break;
  }
  return "mapbox-token";
}

/// A secret's text as the keychain and the fallback file keep it: trimmed,
/// not empty, at most max_bytes. Typed values (providers::ApiKey,
/// app::MapboxToken) become one on a write and are made from one on a read.
/// No stream operator, no formatter: it cannot reach a log by accident.
class Secret {
 public:
  /// What the plain-text fallback can keep with its newline.
  static constexpr std::size_t max_bytes = io::max_key_file_bytes - 1;

  /// `text` without the white space around it; none when that is empty or
  /// longer than max_bytes.
  [[nodiscard]] static std::optional<Secret> make(std::string_view text);

  /// The text of a value already valid: trimmed, not empty, and never
  /// longer than max_bytes (its type's max_bytes says so).
  template <class Valid>
    requires(not std::same_as<Valid, Secret>) and requires(const Valid& v) {
      { v.reveal() } -> std::convertible_to<std::string_view>;
      { Valid::max_bytes } -> std::convertible_to<std::size_t>;
    }
  explicit Secret(const Valid& valid) : text_{valid.reveal()} {
    static_assert(Valid::max_bytes <= max_bytes);
  }

  /// The text itself, for the keychain, the file or the value it becomes.
  [[nodiscard]] std::string_view reveal() const& noexcept { return text_; }
  [[nodiscard]] std::string_view reveal() const&& = delete;

  friend bool operator==(const Secret&, const Secret&) = default;

 private:
  struct Checked {};
  Secret(Checked /*tag*/, std::string text) noexcept : text_{std::move(text)} {}

  std::string text_;
};

/// What a keychain answered (decision 94).
enum class KeychainStatus : std::uint8_t {
  ok,
  not_found,  ///< nothing stored under the account
  /// No keychain backend exists (QtKeychain's NoBackendAvailable or
  /// NotImplemented; on Linux, no Secret Service can be reached at all):
  /// the store may use its file, unless the keychain has answered before.
  unavailable,
  refused,  ///< locked, or the user said no
  failed,   ///< the keychain answered with an error
};

struct KeychainAnswer {
  KeychainStatus status;
  /// What a read found (status ok); none otherwise.
  std::optional<Secret> secret = std::nullopt;
  /// The backend's message, for the log. It never holds the secret.
  std::string detail = {};
};

/// A keychain: entries by account, under one service name. Called on the
/// keychain thread only, with that thread's host object (the
/// QtKeychain-backed one ends the process otherwise: qFatal). Each call
/// answers through `done` once, on the keychain thread, during the call or
/// later; or never, while a backend waits (for the user to unlock a wallet,
/// say). `done` is destroyed unrun when the keychain thread stops first.
class Keychain {
 public:
  using Done = std::function<void(KeychainAnswer)>;

  Keychain() = default;
  Keychain(const Keychain&) = delete;
  Keychain& operator=(const Keychain&) = delete;
  Keychain(Keychain&&) = delete;
  Keychain& operator=(Keychain&&) = delete;
  virtual ~Keychain() = default;

  virtual void read(QObject& host, const QString& account, Done done) = 0;
  virtual void write(QObject& host, const QString& account,
                     const Secret& secret, Done done) = 0;
  virtual void remove(QObject& host, const QString& account, Done done) = 0;
};

/// The platform's keychain through QtKeychain (macOS Keychain, Windows
/// Credential Manager, Secret Service or KWallet on Linux), its entries under
/// `service`.
[[nodiscard]] std::unique_ptr<Keychain> make_system_keychain(QString service);

/// A keychain that does not exist: every call answers unavailable at once,
/// so a store over it keeps every secret in its fallback files.
[[nodiscard]] std::unique_ptr<Keychain> make_no_keychain();

}  // namespace mov::app::detail
