// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The keychain behind SecretStore (docs/gui-design.md §4.12): the platform's,
// through QtKeychain, in the application; a fake in SecretStore's tests.

#include <QObject>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/io/key_file.hpp"

namespace mov::app {

/// A secret's text: trimmed, not empty. Like providers::ApiKey it has no
/// stream operator and no formatter, so it cannot reach a log by accident.
class Secret {
 public:
  /// What the plain-text fallback can keep with its newline.
  static constexpr std::size_t max_bytes = io::max_key_file_bytes - 1;

  /// `text` without the white space around it; none when that is empty or
  /// longer than max_bytes.
  [[nodiscard]] static std::optional<Secret> make(std::string_view text);

  /// The text itself, for the keychain, the file or the key it becomes.
  [[nodiscard]] std::string_view reveal() const& noexcept { return text_; }
  std::string_view reveal() const&& = delete;

  friend bool operator==(const Secret&, const Secret&) = default;

 private:
  explicit Secret(std::string text) noexcept : text_{std::move(text)} {}

  std::string text_;
};

/// What a keychain answered, as SecretStore acts on it.
enum class KeychainStatus : std::uint8_t {
  ok,
  not_found,    ///< nothing stored under the account
  unavailable,  ///< no backend, or it failed: SecretStore uses the file
  refused,      ///< locked, or the user said no: nothing falls back
  failed,       ///< a delete that did not happen
};

struct KeychainAnswer {
  KeychainStatus status;
  /// What a read found (status ok); none otherwise.
  std::optional<Secret> secret = std::nullopt;
  /// The backend's message, for the log. It never holds the secret.
  std::string detail = {};
};

/// A keychain: entries by account, under one service name. SecretStore calls
/// it on the keychain thread only (mov/app/detail/keychain_thread.hpp), with
/// that thread's host object, and each call answers through `done` once, on
/// the keychain thread, during the call or later; or never, while a backend
/// waits (for the user to unlock a wallet, say). `done` is destroyed unrun
/// when the keychain thread stops first.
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
[[nodiscard]] std::shared_ptr<Keychain> make_system_keychain(QString service);

/// A keychain that is never there: every call answers unavailable at once,
/// so a SecretStore over it keeps every secret in its fallback files. For a
/// store that must not reach the user's keychain (AppServicesOptions::
/// in_directory: the render self-test, the tests).
[[nodiscard]] std::shared_ptr<Keychain> make_no_keychain();

}  // namespace mov::app
