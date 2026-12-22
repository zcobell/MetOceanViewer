// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mapbox_setting.hpp"

#include <QPointer>
#include <QString>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/secret_words.hpp"
#include "mov/app/within.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString not_a_token(MapboxTokenError error) {
  switch (error) {
    case MapboxTokenError::empty:
      return QStringLiteral("Enter a token first.");
    case MapboxTokenError::too_long:
      return QStringLiteral("That is not a token: it is too long.");
    case MapboxTokenError::not_printable:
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

/// The state and message of a stored token Mapbox answered about.
[[nodiscard]] MapboxSetting::State state_of(MapboxVerdict verdict) {
  switch (verdict) {
    case MapboxVerdict::accepted:
      return MapboxSetting::State::Accepted;
    case MapboxVerdict::rejected:
      return MapboxSetting::State::Rejected;
    case MapboxVerdict::unverified:
      break;
  }
  return MapboxSetting::State::Unverified;
}

[[nodiscard]] QString checked(MapboxVerdict verdict, SecretStorage storage) {
  switch (verdict) {
    case MapboxVerdict::accepted:
      return kept_in(storage);
    case MapboxVerdict::rejected:
      return QStringLiteral(
          "Mapbox refused the stored token: it may have been deleted or "
          "restricted. Enter a new one, or choose another basemap.");
    case MapboxVerdict::unverified:
      break;
  }
  return kept_in(storage) +
         QStringLiteral(" Mapbox could not be reached to check it.");
}

}  // namespace

MapboxSetting::MapboxSetting(const SecretStore& store, MapboxTokenCheck& check,
                             TimerSource& timers, QObject* parent)
    : QObject{parent}, store_{&store}, check_{&check}, timers_{&timers} {}

MapboxSetting::~MapboxSetting() = default;

std::uint64_t MapboxSetting::begin() {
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
  if (operation != operation_) {
    return;
  }
  ++operation_;  // the late answer is dropped
  settle_message(QStringLiteral(
      "The keychain has not answered; it may be waiting to be unlocked. "
      "Try again once it is."));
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
  waits.answer.then(
      this, [this, operation](const SecretStore::MapboxTokenRead& read) {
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
          settle(State::Absent, std::nullopt,
                 QStringLiteral("No token is stored."));
          return;
        }
        check_stored(operation, *read->value, read->storage);
      });
}

void MapboxSetting::check_stored(std::uint64_t operation, MapboxToken token,
                                 SecretStorage storage) {
  check_->check(token, [self = QPointer{this}, operation, token,
                        storage](MapboxVerdict verdict) mutable {
    if (self.isNull() or operation != self->operation_) {
      return;
    }
    self->settle(state_of(verdict),
                 verdict == MapboxVerdict::rejected
                     ? std::nullopt
                     : std::optional{std::move(token)},
                 checked(verdict, storage));
  });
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
    if (self.isNull() or operation != self->operation_) {
      return;
    }
    if (verdict == MapboxVerdict::rejected) {
      self->settle_message(QStringLiteral(
          "Mapbox refused that token, so it was not saved. Check that it is "
          "a public token (it starts with pk.) and that its URL "
          "restrictions, if any, allow this app."));
      return;
    }
    self->store(operation, std::move(typed), verdict);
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
  waits.answer.then(this, [this, operation, verdict, token = std::move(token)](
                              const SecretStore::Write& written) {
    if (operation != operation_) {
      return;
    }
    if (not written) {
      settle_message(QStringLiteral("The token was not saved. ") +
                     why(written.error()));
      return;
    }
    settle(state_of(verdict), token, checked(verdict, written->storage));
  });
}

void MapboxSetting::remove() {
  if (busy_) {
    return;
  }
  const std::uint64_t operation = begin();
  Bounded<SecretStore::Remove> waits =
      bounded(store_->remove_mapbox_token().result, *timers_, *this,
              mapbox_setting_bound);
  waits.within_bound.then(
      this, [this, operation](const Within<SecretStore::Remove>& within) {
        if (std::holds_alternative<TimedOut>(within)) {
          not_answered(operation);
        }
      });
  waits.answer.then(this, [this,
                           operation](const SecretStore::Remove& removed) {
    if (operation != operation_) {
      return;
    }
    // The file goes even when the keychain refused: the map stops
    // using the token either way.
    if (not removed) {
      settle(
          State::Unknown, std::nullopt,
          QStringLiteral("The token was not removed. ") + why(removed.error()));
      return;
    }
    settle(State::Absent, std::nullopt, QStringLiteral("No token is stored."));
  });
}

}  // namespace mov::app
