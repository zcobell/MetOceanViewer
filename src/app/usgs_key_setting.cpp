// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/usgs_key_setting.hpp"

#include <QPointer>
#include <QString>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/app/secret_words.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/app/within.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

namespace {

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

/// Why the keychain or the file let an operation on the key down.
template <class Error>
[[nodiscard]] QString why(const Error& error) {
  return secret_failure(error, u"key");
}

[[nodiscard]] QString kept_in(SecretStorage storage) {
  return QStringLiteral("A key is kept in %1.").arg(secret_place(storage));
}

}  // namespace

UsgsKeySetting::UsgsKeySetting(const SecretStore& store,
                               providers::Network& network, TimerSource& timers,
                               QObject* parent)
    : QObject{parent}, store_{&store}, network_{&network}, timers_{&timers} {}

UsgsKeySetting::~UsgsKeySetting() = default;

std::uint64_t UsgsKeySetting::begin() {
  if (reading_) {
    read_control_.cancel();
    reading_ = false;
  }
  return ++operation_;
}

void UsgsKeySetting::settle(State state, QString message) {
  state_ = state;
  busy_ = false;
  reading_ = false;
  message_ = std::move(message);
  Q_EMIT changed();
}

void UsgsKeySetting::settle_read(const UsgsKeyOutcome& outcome) {
  std::visit(core::Overloaded{
                 [this](const UsgsKeyFound& found) {
                   settle(State::Stored, kept_in(found.storage));
                 },
                 [this](const UsgsKeyAbsent&) {
                   settle(State::Absent, QStringLiteral("No key is stored."));
                 },
                 [this](const UsgsKeyUnusable& unusable) {
                   settle(
                       State::Unusable,
                       QStringLiteral("The key kept in %1 is not a valid key; "
                                      "enter a new one.")
                           .arg(secret_place(unusable.storage)));
                 },
                 [this](const UsgsKeyFailed& failed) {
                   settle(State::Failed,
                          QStringLiteral("The key could not be read. ") +
                              why(failed.error));
                 },
                 // `answer` never holds it; `ended`'s is not_answered's.
                 [](const UsgsKeyTimedOut&) {}},
             outcome);
}

void UsgsKeySetting::not_answered(std::uint64_t operation) {
  if (operation != operation_) {
    return;
  }
  busy_ = false;
  reading_ = false;
  message_ = QStringLiteral(
      "The keychain has not answered; it may be waiting to be unlocked. "
      "Its answer shows here when it comes.");
  Q_EMIT changed();
}

void UsgsKeySetting::load() {
  if (busy_ or reading_ or state_ != State::Unknown) {
    return;
  }
  const std::uint64_t operation = begin();
  reading_ = true;
  Q_EMIT changed();
  // The startup's read gave the Network its key: this one only reports.
  UsgsKeyLoad read =
      load_usgs_key(*store_, *timers_, *this, usgs_key_setting_bound,
                    [](const providers::ApiKey&) {});
  read_control_ = std::move(read.control);
  read.ended.then(this, [this, operation](const UsgsKeyOutcome& ended) {
    if (std::holds_alternative<UsgsKeyTimedOut>(ended)) {
      not_answered(operation);
    }
  });
  // In time, `answer` finishes first (within.hpp): `ended` then finds the
  // operation settled and holds no TimedOut.
  read.answer
      .then(this,
            [this, operation](const UsgsKeyOutcome& answer) {
              if (operation == operation_) {
                settle_read(answer);
              }
            })
      // The keychain cancelled the read; a read this setting superseded
      // (begin) or a setting being destroyed (the guard) is dropped.
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->settle(State::Failed,
                          QStringLiteral("The key could not be read: the "
                                         "keychain cancelled the read."));
        }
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
  const std::uint64_t operation = begin();
  busy_ = true;
  Q_EMIT changed();
  Bounded<SecretStore::Write> waits =
      bounded(store_->write_usgs_key(*key).result, *timers_, *this,
              usgs_key_setting_bound);
  waits.within_bound.then(
      this, [this, operation](const Within<SecretStore::Write>& within) {
        if (std::holds_alternative<TimedOut>(within)) {
          not_answered(operation);
        }
      });
  waits.answer
      .then(this,
            [this, operation,
             typed = *std::move(key)](const SecretStore::Write& written) {
              if (operation != operation_) {
                return;  // superseded: the later operation's answer stands
              }
              if (not written) {
                settle(state_, QStringLiteral("The key was not saved. ") +
                                   why(written.error()));
                return;
              }
              network_->set_usgs_key(typed);
              settle(State::Stored, kept_in(written->storage));
            })
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->settle(
              setting->state_,
              QStringLiteral("The key was not saved: the keychain "
                             "cancelled the operation; try again."));
        }
      });
  return true;
}

void UsgsKeySetting::remove() {
  if (busy_) {
    return;
  }
  const std::uint64_t operation = begin();
  busy_ = true;
  Q_EMIT changed();
  Bounded<SecretStore::Remove> waits =
      bounded(store_->remove_usgs_key().result, *timers_, *this,
              usgs_key_setting_bound);
  waits.within_bound.then(
      this, [this, operation](const Within<SecretStore::Remove>& within) {
        if (std::holds_alternative<TimedOut>(within)) {
          not_answered(operation);
        }
      });
  waits.answer
      .then(this,
            [this, operation](const SecretStore::Remove& removed) {
              if (operation != operation_) {
                return;
              }
              // The file goes even when the keychain refused: the key is
              // no longer the Network's either way.
              network_->set_usgs_key(std::nullopt);
              if (not removed) {
                settle(State::Unknown,
                       QStringLiteral("The key was not removed. ") +
                           why(removed.error()));
                return;
              }
              settle(State::Absent, QStringLiteral("No key is stored."));
            })
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->network_->set_usgs_key(std::nullopt);
          setting->settle(
              State::Unknown,
              QStringLiteral("The key was not removed: the keychain "
                             "cancelled the operation; try again."));
        }
      });
}

}  // namespace mov::app
