// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <optional>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"

namespace mov::app {

/// How long the page waits for the keychain before it lets the user act
/// again (a wallet waiting to be unlocked holds every operation).
inline constexpr std::chrono::milliseconds mapbox_setting_bound{10'000};

/// The Mapbox access token (docs/gui-design.md §4.12, §5.1): the one the
/// map may use, and the user's Save and Remove under Settings › Map. The
/// token is never shown: the field takes a new one.
///
/// - load() reads the store once and checks what it finds with Mapbox
///   (MapboxTokenCheck). MapSettings calls it when the user's basemap is
///   Mapbox; the Settings page when it shows.
/// - save() checks the text (MapboxToken::make), then asks Mapbox, and
///   stores it unless Mapbox refused it: a refused token is not kept, and
///   the one stored before stays.
/// - usable() is the token the map is made with: one Mapbox accepted, or
///   one it could not be asked about (unverified: the map tries it).
/// - One operation at a time: save() and remove() are refused while one
///   runs (busy). A keychain operation is bounded by mapbox_setting_bound:
///   past it busy clears, the message says the keychain has not answered,
///   and its late answer is dropped.
/// - An answer that arrives after this object is gone is dropped.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `MapboxSetting`. Not final: QML's registration derives from it.
class MapboxSetting : public QObject {
  Q_OBJECT
  Q_PROPERTY(State state READ state NOTIFY changed FINAL)
  /// An operation runs: Save and Remove are refused.
  Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
  /// What the state means, or why the last operation failed: plain text.
  Q_PROPERTY(QString message READ message NOTIFY changed FINAL)

 public:
  enum class State : quint8 {
    Unknown,     ///< not read yet, or the keychain has not answered
    Absent,      ///< no token is stored
    Accepted,    ///< a token is stored, and Mapbox took it
    Unverified,  ///< a token is stored; Mapbox could not be asked
    Rejected,    ///< a token is stored, and Mapbox refused it
    Unusable,    ///< what is stored is not a token
    Failed,      ///< the store could not be read
  };
  Q_ENUM(State)

  /// `store`, `check` and `timers` outlive this object.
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
  /// The token the map may be made with (Accepted or Unverified), or none.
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

 Q_SIGNALS:
  void changed();
  /// usable() changed.
  void usableChanged();

 private:
  /// A new operation: its number; busy.
  [[nodiscard]] std::uint64_t begin();
  /// Ends the operation in `state`, with `usable` as the map's token.
  void settle(State state, std::optional<MapboxToken> usable, QString message);
  /// Ends the operation, the state and token unchanged.
  void settle_message(QString message);
  /// Asks Mapbox about the stored `token` (load()).
  void check_stored(std::uint64_t operation, MapboxToken token,
                    SecretStorage storage);
  /// Stores `token`, which Mapbox did not refuse (save()).
  void store(std::uint64_t operation, MapboxToken token, MapboxVerdict verdict);
  /// The bound passed before keychain operation `operation` answered.
  void not_answered(std::uint64_t operation);

  const SecretStore* store_;
  MapboxTokenCheck* check_;
  TimerSource* timers_;
  State state_ = State::Unknown;
  bool busy_ = false;
  QString message_;
  std::optional<MapboxToken> usable_;
  /// The latest operation's number: an answer to an earlier one is dropped.
  std::uint64_t operation_ = 0;
};

}  // namespace mov::app
