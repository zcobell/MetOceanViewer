// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mapbox_setting.hpp"

#include <QPointer>
#include <QString>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/secret_words.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/within.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString not_a_token(MapboxTokenError error) {
  switch (error) {
    case MapboxTokenError::empty:
      return QStringLiteral("Enter a token first.");
    case MapboxTokenError::too_long:
      return QStringLiteral("That is not a token: it is too long.");
    case MapboxTokenError::secret:
      return QStringLiteral(
          "That is a secret token (sk.), which must never leave your Mapbox "
          "account. Use a public token: it starts with pk.");
    case MapboxTokenError::bad_character:
      break;
  }
  return QStringLiteral(
      "That is not a token: it has a space or a character a token never "
      "has.");
}

template <class Error>
[[nodiscard]] QString why(const Error& error) {
  return secret_failure(error, u"token");
}

[[nodiscard]] QString kept_in(SecretStorage storage) {
  return QStringLiteral("A token is kept in %1.").arg(secret_place(storage));
}

/// The state of a stored token Mapbox answered about.
[[nodiscard]] MapboxSetting::State state_of(MapboxVerdict verdict) {
  switch (verdict) {
    case MapboxVerdict::accepted:
      return MapboxSetting::State::Accepted;
    case MapboxVerdict::rejected:
      return MapboxSetting::State::Rejected;
    case MapboxVerdict::unreachable:
      return MapboxSetting::State::Unreachable;
    case MapboxVerdict::unverified:
      break;
  }
  return MapboxSetting::State::Unverified;
}

/// The map may use a token with this verdict.
[[nodiscard]] bool usable_with(MapboxVerdict verdict) {
  return verdict == MapboxVerdict::accepted or
         verdict == MapboxVerdict::unverified;
}

[[nodiscard]] QString checked(MapboxVerdict verdict, SecretStorage storage) {
  switch (verdict) {
    case MapboxVerdict::accepted:
      return kept_in(storage);
    case MapboxVerdict::rejected:
      return QStringLiteral(
          "Mapbox refused the stored token: it may have been deleted or "
          "restricted. Enter a new one, or choose another map style.");
    case MapboxVerdict::unreachable:
      return kept_in(storage) +
             QStringLiteral(
                 " Mapbox cannot be reached, so the map shows OpenFreeMap "
                 "and asks Mapbox again later.");
    case MapboxVerdict::unverified:
      break;
  }
  return kept_in(storage) +
         QStringLiteral(
             " Mapbox's answer did not say whether it takes it; the map "
             "tries it.");
}

[[nodiscard]] QString not_answered_yet() {
  return QStringLiteral(
      "The keychain has not answered; it may be waiting to be unlocked. Its "
      "answer shows here when it comes.");
}

}  // namespace

MapboxSetting::MapboxSetting(const SecretStore& store, MapboxTokenCheck& check,
                             TimerSource& timers, QObject* parent)
    : QObject{parent},
      store_{&store},
      check_{&check},
      timers_{&timers},
      retry_{timers.make_timer([this] { stored_check(); })} {}

// The checks under way would answer a gone object: none answers now.
MapboxSetting::~MapboxSetting() { check_->cancel(); }

std::uint64_t MapboxSetting::begin() {
  // A keychain operation supersedes a check of the stored token, which is
  // stopped.
  ++checking_;
  retry_->stop();
  if (asking_) {
    asking_ = false;
    check_->cancel();
  }
  busy_ = true;
  Q_EMIT changed();
  return ++operation_;
}

void MapboxSetting::settle(State state, std::optional<MapboxToken> usable,
                           QString message) {
  const bool token_changed = usable != usable_;
  state_ = state;
  usable_ = std::move(usable);
  busy_ = false;
  message_ = std::move(message);
  Q_EMIT changed();
  if (token_changed) {
    Q_EMIT usableChanged();
  }
}

void MapboxSetting::settle_message(QString message) {
  busy_ = false;
  message_ = std::move(message);
  Q_EMIT changed();
}

void MapboxSetting::not_answered(std::uint64_t operation) {
  // The answer still applies when it comes, unless a later operation
  // started: the keychain and this object then agree again.
  if (operation == operation_ and busy_) {
    settle_message(not_answered_yet());
  }
}

void MapboxSetting::load() {
  if (busy_ or state_ != State::Unknown) {
    return;
  }
  const std::uint64_t operation = begin();
  Bounded<SecretStore::MapboxTokenRead> waits =
      bounded(store_->read_mapbox_token().result, *timers_, *this,
              mapbox_setting_bound);
  waits.within_bound.then(
      this,
      [this, operation](const Within<SecretStore::MapboxTokenRead>& within) {
        if (std::holds_alternative<TimedOut>(within)) {
          not_answered(operation);
        }
      });
  waits.answer
      .then(this,
            [this, operation](const SecretStore::MapboxTokenRead& read) {
              if (operation != operation_) {
                return;
              }
              if (not read) {
                if (const auto* invalid =
                        std::get_if<StoredSecretInvalid>(&read.error())) {
                  settle(State::Unusable, std::nullopt,
                         QStringLiteral("The token kept in %1 is not a valid "
                                        "token; enter a new one.")
                             .arg(secret_place(invalid->storage)));
                  return;
                }
                settle(State::Failed, std::nullopt,
                       QStringLiteral("The token could not be read. ") +
                           why(read.error()));
                return;
              }
              if (not read->value) {
                stored_.reset();
                settle(State::Absent, std::nullopt,
                       QStringLiteral("No token is stored."));
                return;
              }
              check_stored(*read->value, read->storage);
            })
      // The keychain cancelled the read (or this object is going: the
      // guard drops it).
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->settle(State::Failed, std::nullopt,
                          QStringLiteral("The token could not be read: the "
                                         "keychain cancelled the read."));
        }
      });
}

void MapboxSetting::check_stored(MapboxToken token, SecretStorage storage) {
  stored_ = token;
  storage_ = storage;
  retry_wait_ = mapbox_retry_first;
  // Decision 117: the map is made with it now, while Mapbox is asked.
  settle(State::Checking, std::move(token),
         kept_in(storage) + QStringLiteral(" Mapbox is being asked about it."));
  stored_check();
}

void MapboxSetting::stored_check() {
  if (not stored_) {
    return;
  }
  const std::uint64_t checking = ++checking_;
  asking_ = true;
  check_->check(*stored_,
                [self = QPointer{this}, checking](MapboxVerdict verdict) {
                  if (auto* const setting = self.data();
                      setting != nullptr and checking == setting->checking_) {
                    setting->asking_ = false;
                    setting->settle_verdict(verdict);
                  }
                });
}

void MapboxSetting::recheck() {
  if (state_ == State::Unreachable and not busy_) {
    retry_->stop();
    stored_check();
  }
}

void MapboxSetting::settle_verdict(MapboxVerdict verdict) {
  if (not stored_) {
    return;
  }
  if (verdict == MapboxVerdict::unreachable) {
    retry_->start(retry_wait_);
    retry_wait_ = std::min(retry_wait_ * 2, mapbox_retry_longest);
  } else {
    retry_->stop();
    retry_wait_ = mapbox_retry_first;
  }
  settle(state_of(verdict), usable_with(verdict) ? stored_ : std::nullopt,
         checked(verdict, storage_));
}

bool MapboxSetting::save(const QString& text) {
  if (busy_) {
    return false;
  }
  auto token = MapboxToken::make(text.toStdString());
  if (not token) {
    message_ = not_a_token(token.error());
    Q_EMIT changed();
    return false;
  }
  const std::uint64_t operation = begin();
  check_->check(*token, [self = QPointer{this}, operation,
                         typed = *token](MapboxVerdict verdict) mutable {
    auto* const setting = self.data();
    if (setting == nullptr or operation != setting->operation_) {
      return;
    }
    if (verdict == MapboxVerdict::rejected) {
      setting->settle_message(QStringLiteral(
          "Mapbox refused that token, so it was not saved. Check that it is "
          "a public token (it starts with pk.) and that its URL "
          "restrictions, if any, allow this app."));
      return;
    }
    setting->store(operation, std::move(typed), verdict);
  });
  return true;
}

void MapboxSetting::store(std::uint64_t operation, MapboxToken token,
                          MapboxVerdict verdict) {
  Bounded<SecretStore::Write> waits =
      bounded(store_->write_mapbox_token(token).result, *timers_, *this,
              mapbox_setting_bound);
  waits.within_bound.then(
      this, [this, operation](const Within<SecretStore::Write>& within) {
        if (std::holds_alternative<TimedOut>(within)) {
          not_answered(operation);
        }
      });
  waits.answer
      .then(this,
            [this, operation, verdict,
             token = std::move(token)](const SecretStore::Write& written) {
              if (operation != operation_) {
                return;
              }
              if (not written) {
                settle_message(QStringLiteral("The token was not saved. ") +
                               why(written.error()));
                return;
              }
              stored_ = token;
              storage_ = written->storage;
              retry_wait_ = mapbox_retry_first;
              settle_verdict(verdict);
              Q_EMIT saved();
            })
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->settle_message(
              QStringLiteral("The token was not saved: the keychain "
                             "cancelled the operation; try again."));
        }
      });
}

void MapboxSetting::remove() {
  if (busy_) {
    return;
  }
  const std::uint64_t operation = begin();
  // The map stops using the token now, whatever the keychain answers.
  stored_.reset();
  if (usable_) {
    usable_.reset();
    Q_EMIT usableChanged();
  }
  Bounded<SecretStore::Remove> waits =
      bounded(store_->remove_mapbox_token().result, *timers_, *this,
              mapbox_setting_bound);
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
              // The file goes even when the keychain refused.
              if (not removed) {
                settle(State::NotRemoved, std::nullopt,
                       QStringLiteral("The token was not removed. ") +
                           why(removed.error()));
                return;
              }
              settle(State::Absent, std::nullopt,
                     QStringLiteral("No token is stored."));
            })
      .onCanceled(this, [self = QPointer{this}, operation] {
        if (auto* const setting = self.data();
            setting != nullptr and operation == setting->operation_) {
          setting->settle(
              State::NotRemoved, std::nullopt,
              QStringLiteral("The token was not removed: the "
                             "keychain cancelled the operation; try "
                             "again."));
        }
      });
}

}  // namespace mov::app
