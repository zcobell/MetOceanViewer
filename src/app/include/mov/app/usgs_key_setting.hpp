// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <cstdint>

#include "mov/app/secret_store.hpp"
#include "mov/providers/network.hpp"

namespace mov::app {

/// The USGS API key under Settings › Data sources (docs/gui-design.md
/// §4.12, W-K): whether one is stored and where, and the user's Save and
/// Remove. The key itself is never shown: the field takes a new one.
///
/// - load() reads the store once, when the page is first shown (the
///   startup's own read, usgs_key.hpp, feeds the Network and is not this
///   one's).
/// - save() checks the text (providers::ApiKey::make), writes it, and
///   gives it to the Network once it is stored (decision 95: later USGS
///   requests use it). remove() removes it from the store and the Network.
/// - One operation at a time: a call while one runs is ignored. An answer
///   that arrives after this object is gone is dropped.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `UsgsKeySetting`. Not final: QML's registration derives from it.
class UsgsKeySetting : public QObject {
  Q_OBJECT
  Q_PROPERTY(State state READ state NOTIFY changed FINAL)
  /// An operation is under way.
  Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
  /// What the state means, or why the last operation failed: plain text.
  Q_PROPERTY(QString message READ message NOTIFY changed FINAL)

 public:
  enum class State : std::uint8_t {
    Unknown,   ///< not read yet
    Absent,    ///< no key is stored
    Stored,    ///< a key is stored
    Unusable,  ///< what is stored is not a key
    Failed,    ///< the store could not be read
  };
  Q_ENUM(State)

  /// `store` and `network` outlive this object.
  UsgsKeySetting(const SecretStore& store, providers::Network& network,
                 QObject* parent = nullptr);
  UsgsKeySetting(const UsgsKeySetting&) = delete;
  UsgsKeySetting& operator=(const UsgsKeySetting&) = delete;
  UsgsKeySetting(UsgsKeySetting&&) = delete;
  UsgsKeySetting& operator=(UsgsKeySetting&&) = delete;
  ~UsgsKeySetting() override;

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] bool busy() const noexcept { return busy_; }
  [[nodiscard]] QString message() const { return message_; }

  /// Reads the store, unless it was read already or an operation runs.
  Q_INVOKABLE void load();
  /// Stores `text` as the key. False, with the reason in message(), when
  /// it is not a key or an operation runs; true once the write started.
  Q_INVOKABLE bool save(const QString& text);
  /// Removes the stored key.
  Q_INVOKABLE void remove();

 Q_SIGNALS:
  void changed();

 private:
  void settle(State state, QString message);

  const SecretStore* store_;
  providers::Network* network_;
  State state_ = State::Unknown;
  bool busy_ = false;
  QString message_;
};

}  // namespace mov::app
