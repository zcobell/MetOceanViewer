// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/usgs_key_setting.hpp"

#include <QString>
#include <optional>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString where(SecretStorage storage) {
  switch (storage) {
    case SecretStorage::keychain:
      return QStringLiteral("the system keychain");
    case SecretStorage::file:
      break;
  }
  return QStringLiteral(
      "a file only you can read (this system has no keychain)");
}

[[nodiscard]] QString not_a_key(providers::ApiKeyError error) {
  switch (error) {
    case providers::ApiKeyError::empty:
      return QStringLiteral("Enter a key first.");
    case providers::ApiKeyError::too_long:
      return QStringLiteral("That is not a key: it is too long.");
    case providers::ApiKeyError::not_printable:
      break;
  }
  return QStringLiteral(
      "That is not a key: it has a space or a character a key never has.");
}

/// Why the keychain or the file let an operation down, in a sentence.
template <class Error>
[[nodiscard]] QString why(const Error& error) {
  return std::visit(
      core::Overloaded{
          [](const KeychainRefused&) {
            return QStringLiteral("The keychain refused: it may be locked.");
          },
          [](const KeychainFailed&) {
            return QStringLiteral("The keychain failed; try again.");
          },
          [](const io::KeyFileError&) {
            return QStringLiteral("The key file could not be read.");
          },
          [](const io::FileError&) {
            return QStringLiteral("The key file could not be written.");
          },
          [](const StoredSecretInvalid&) {
            return QStringLiteral("What is stored is not a key.");
          },
          [](const NoFallbackDirectory&) {
            return QStringLiteral(
                "There is no keychain and no folder to keep it in.");
          }},
      error);
}

}  // namespace

UsgsKeySetting::UsgsKeySetting(const SecretStore& store,
                               providers::Network& network, QObject* parent)
    : QObject{parent}, store_{&store}, network_{&network} {}

UsgsKeySetting::~UsgsKeySetting() = default;

void UsgsKeySetting::settle(State state, QString message) {
  state_ = state;
  busy_ = false;
  message_ = std::move(message);
  Q_EMIT changed();
}

void UsgsKeySetting::load() {
  if (busy_ or state_ != State::Unknown) {
    return;
  }
  busy_ = true;
  Q_EMIT changed();
  store_->read_usgs_key().result.then(
      this, [this](const SecretStore::UsgsKeyRead& read) {
        if (not read) {
          if (const auto* invalid =
                  std::get_if<StoredSecretInvalid>(&read.error())) {
            settle(State::Unusable,
                   QStringLiteral("The key kept in %1 is not a valid key; "
                                  "enter a new one.")
                       .arg(where(invalid->storage)));
            return;
          }
          settle(State::Failed, QStringLiteral("The key could not be read. ") +
                                    why(read.error()));
          return;
        }
        if (not read->value) {
          settle(State::Absent, QStringLiteral("No key is stored."));
          return;
        }
        settle(
            State::Stored,
            QStringLiteral("A key is kept in %1.").arg(where(read->storage)));
      });
}

bool UsgsKeySetting::save(const QString& text) {
  if (busy_) {
    return false;
  }
  auto key = providers::ApiKey::make(text.toStdString());
  if (not key) {
    message_ = not_a_key(key.error());
    Q_EMIT changed();
    return false;
  }
  busy_ = true;
  Q_EMIT changed();
  store_->write_usgs_key(*key).result.then(
      this, [this, typed = *std::move(key)](const SecretStore::Write& written) {
        if (not written) {
          settle(state_, QStringLiteral("The key was not saved. ") +
                             why(written.error()));
          return;
        }
        network_->set_usgs_key(typed);
        settle(State::Stored, QStringLiteral("A key is kept in %1.")
                                  .arg(where(written->storage)));
      });
  return true;
}

void UsgsKeySetting::remove() {
  if (busy_) {
    return;
  }
  busy_ = true;
  Q_EMIT changed();
  store_->remove_usgs_key().result.then(
      this, [this](const SecretStore::Remove& removed) {
        // The file goes even when the keychain refused: the key is no
        // longer the Network's either way.
        network_->set_usgs_key(std::nullopt);
        if (not removed) {
          settle(State::Unknown, QStringLiteral("The key was not removed. ") +
                                     why(removed.error()));
          return;
        }
        settle(State::Absent, QStringLiteral("No key is stored."));
      });
}

}  // namespace mov::app
