// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// How long the page waits for the keychain before it lets the user act
/// again (a wallet waiting to be unlocked holds every operation).
inline constexpr std::chrono::milliseconds mapbox_setting_bound{10'000};

/// When Mapbox could not be reached, the first wait before it is asked
/// again; each wait after doubles, up to mapbox_retry_longest.
inline constexpr std::chrono::milliseconds mapbox_retry_first{30'000};
inline constexpr std::chrono::milliseconds mapbox_retry_longest{600'000};

/// The Mapbox access token (docs/gui-design.md §4.12, §5.1, decision 117):
/// the one the map may use, and the user's Save and Remove under Settings
/// › Map. The token is never shown: the field takes a new one.
///
/// - load() reads the store once. A stored token is usable at once
///   (Checking), so the map is made with it without waiting for Mapbox,
///   and is checked with Mapbox meanwhile (MapboxTokenCheck): accepted or
///   unverified (an answer that says neither) it stays usable; rejected it
///   is not; unreachable (no answer) it is not usable until Mapbox answers.
///   MapSettings calls load() when the user's basemap is Mapbox; the
///   Settings page when it shows.
/// - Unreachable, the stored token is checked again after
///   mapbox_retry_first, then after waits that double up to
///   mapbox_retry_longest, and at once on recheck() (ui calls it when the
///   network comes back).
/// - save() checks the text (MapboxToken::make), then asks Mapbox, and
///   stores it unless Mapbox refused it: a refused token is not kept, and
///   the one stored before stays. A token Mapbox could not be asked about
///   is stored, and is checked again as above. saved() says it was stored.
/// - remove() removes the stored token; the map stops using it even when
///   the keychain refuses (NotRemoved).
/// - One keychain operation at a time: save() and remove() are refused
///   while one runs (busy). An operation is bounded by
///   mapbox_setting_bound: past it busy clears and the message says the
///   keychain has not answered; its answer still applies when it comes,
///   unless a later operation started. An operation the keychain cancels
///   ends with a message saying so.
/// - An answer that arrives after this object is gone is dropped, and the
///   checks under way are cancelled with it.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `MapboxSetting`. Not final: QML's registration derives from it.
class MapboxSetting : public QObject {
  Q_OBJECT
  Q_PROPERTY(State state READ state NOTIFY changed FINAL)
  /// A keychain operation, or a Save's check, runs: Save and Remove are
  /// refused.
  Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
  /// What the state means, or why the last operation failed: plain text.
  Q_PROPERTY(QString message READ message NOTIFY changed FINAL)

 public:
  enum class State : quint8 {
    Unknown,      ///< not read yet, or the keychain has not answered
    Absent,       ///< no token is stored
    Checking,     ///< a token is stored, usable while Mapbox is asked
    Accepted,     ///< a token is stored, and Mapbox took it
    Unverified,   ///< a token is stored; Mapbox's answer said neither
    Unreachable,  ///< a token is stored; Mapbox could not be reached
    Rejected,     ///< a token is stored, and Mapbox refused it
    Unusable,     ///< what is stored is not a token
    Failed,       ///< the store could not be read
    NotRemoved,   ///< the store kept the token Remove asked it to remove
  };
  Q_ENUM(State)

  /// `store`, `check` and `timers` outlive this object. `check` serves
  /// this object alone: its cancel() stops every check under way.
  MapboxSetting(const SecretStore& store, MapboxTokenCheck& check,
                TimerSource& timers, QObject* parent = nullptr);
  MapboxSetting(const MapboxSetting&) = delete;
  MapboxSetting& operator=(const MapboxSetting&) = delete;
  MapboxSetting(MapboxSetting&&) = delete;
  MapboxSetting& operator=(MapboxSetting&&) = delete;
  ~MapboxSetting() override;

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] bool busy() const noexcept { return busy_; }
  [[nodiscard]] QString message() const { return message_; }
  /// The token the map may be made with (Checking, Accepted or
  /// Unverified), or none.
  [[nodiscard]] const std::optional<MapboxToken>& usable() const noexcept {
    return usable_;
  }

  /// Reads the store and checks the token, unless it was read already or
  /// an operation runs.
  Q_INVOKABLE void load();
  /// Checks `text` with Mapbox and stores it unless refused. False, with
  /// the reason in message(), when it is not a token or an operation runs;
  /// true once the check started.
  Q_INVOKABLE bool save(const QString& text);
  /// Removes the stored token; ignored while an operation runs.
  Q_INVOKABLE void remove();
  /// Asks Mapbox again now about a stored token it could not be reached
  /// for (Unreachable); otherwise nothing.
  void recheck();

 Q_SIGNALS:
  void changed();
  /// usable() changed.
  void usableChanged();
  /// save() stored the token.
  void saved();

 private:
  /// A new keychain operation: its number; busy.
  [[nodiscard]] std::uint64_t begin();
  /// Ends the operation in `state`, with `usable` as the map's token.
  void settle(State state, std::optional<MapboxToken> usable, QString message);
  /// Ends the operation, the state and token unchanged.
  void settle_message(QString message);
  /// `token` is the stored one now, in `storage`: usable while Mapbox is
  /// asked (stored_check).
  void check_stored(MapboxToken token, SecretStorage storage);
  /// Asks Mapbox about the stored token.
  void stored_check();
  /// Stores `token`, which Mapbox did not refuse (save()).
  void store(std::uint64_t operation, MapboxToken token, MapboxVerdict verdict);
  /// Ends in the stored token's verdict; unreachable starts the retry.
  void settle_verdict(MapboxVerdict verdict);
  /// The bound passed before keychain operation `operation` answered.
  void not_answered(std::uint64_t operation);

  const SecretStore* store_;
  MapboxTokenCheck* check_;
  TimerSource* timers_;
  State state_ = State::Unknown;
  bool busy_ = false;
  QString message_;
  std::optional<MapboxToken> usable_;
  /// The stored token, as last read or written, and where it is kept.
  std::optional<MapboxToken> stored_;
  SecretStorage storage_ = SecretStorage::keychain;
  /// The latest keychain operation's number: an answer to an earlier one
  /// is dropped.
  std::uint64_t operation_ = 0;
  /// The latest check of the stored token: an answer to an earlier one is
  /// dropped.
  std::uint64_t checking_ = 0;
  /// A check of the stored token is under way.
  bool asking_ = false;
  /// Asks Mapbox again while it is unreachable.
  std::unique_ptr<Timer> retry_;
  std::chrono::milliseconds retry_wait_ = mapbox_retry_first;
};

}  // namespace mov::app
