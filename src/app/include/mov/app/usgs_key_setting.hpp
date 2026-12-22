// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>

#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/providers/network.hpp"

namespace mov::app {

/// How long the page waits for the keychain before it lets the user act
/// again (a wallet waiting to be unlocked holds every operation).
inline constexpr std::chrono::milliseconds usgs_key_setting_bound{10'000};

/// The USGS API key under Settings › Data sources (docs/gui-design.md
/// §4.12, W-K): whether one is stored and where, and the user's Save and
/// Remove. The key itself is never shown: the field takes a new one.
///
/// - load() reads the store once, when the page is first shown, with
///   load_usgs_key (usgs_key.hpp): the startup's read gave the Network its
///   key already, so this one only reports what is stored.
/// - save() checks the text (providers::ApiKey::make), writes it, and
///   gives it to the Network once it is stored (decision 95: later USGS
///   requests use it). remove() removes it from the store and the Network.
/// - Every wait is bounded by usgs_key_setting_bound: past it, reading()
///   or busy() clears and the message says the keychain has not answered;
///   the late answer is still shown when it comes.
/// - The latest operation wins: save() and remove() supersede a pending
///   read (cancelled) and a write or removal past its bound (its answer is
///   dropped). This relies on SecretStore running its operations one at a
///   time, in order: the latest one is also the last to reach the store,
///   so what it answers is what is stored. Within its bound, a write or
///   removal is not superseded: save() and remove() are refused then.
/// - An answer that arrives after this object is gone is dropped.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `UsgsKeySetting`. Not final: QML's registration derives from it.
class UsgsKeySetting : public QObject {
  Q_OBJECT
  Q_PROPERTY(State state READ state NOTIFY changed FINAL)
  /// A write or removal awaits its answer, within the bound: Save and
  /// Remove are refused.
  Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
  /// The page's read awaits its answer, within the bound.
  Q_PROPERTY(bool reading READ reading NOTIFY changed FINAL)
  /// What the state means, or why the last operation failed: plain text.
  Q_PROPERTY(QString message READ message NOTIFY changed FINAL)

 public:
  enum class State : quint8 {
    Unknown,   ///< not read yet, or the keychain has not answered
    Absent,    ///< no key is stored
    Stored,    ///< a key is stored
    Unusable,  ///< what is stored is not a key
    Failed,    ///< the store could not be read
  };
  Q_ENUM(State)

  /// `store`, `network` and `timers` outlive this object.
  UsgsKeySetting(const SecretStore& store, providers::Network& network,
                 TimerSource& timers, QObject* parent = nullptr);
  UsgsKeySetting(const UsgsKeySetting&) = delete;
  UsgsKeySetting& operator=(const UsgsKeySetting&) = delete;
  UsgsKeySetting(UsgsKeySetting&&) = delete;
  UsgsKeySetting& operator=(UsgsKeySetting&&) = delete;
  ~UsgsKeySetting() override;

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] bool busy() const noexcept { return busy_; }
  [[nodiscard]] bool reading() const noexcept { return reading_; }
  [[nodiscard]] QString message() const { return message_; }

  /// Reads the store, unless it was read already or an operation waits.
  Q_INVOKABLE void load();
  /// Stores `text` as the key. False, with the reason in message(), when
  /// it is not a key or a write or removal is within its bound; true once
  /// the write started.
  Q_INVOKABLE bool save(const QString& text);
  /// Removes the stored key; ignored while a write or removal is within
  /// its bound.
  Q_INVOKABLE void remove();

 Q_SIGNALS:
  void changed();

 private:
  /// A new operation: supersedes what waits; its number.
  [[nodiscard]] std::uint64_t begin();
  void settle(State state, QString message);
  void settle_read(const UsgsKeyOutcome& outcome);
  /// The bound passed before operation `operation` was answered.
  void not_answered(std::uint64_t operation);

  const SecretStore* store_;
  providers::Network* network_;
  TimerSource* timers_;
  State state_ = State::Unknown;
  bool busy_ = false;
  bool reading_ = false;
  QString message_;
  /// The latest operation's number: an answer to an earlier one is dropped.
  std::uint64_t operation_ = 0;
  /// The pending read's, cancelled when an operation supersedes it.
  SecretControl read_control_;
};

}  // namespace mov::app
