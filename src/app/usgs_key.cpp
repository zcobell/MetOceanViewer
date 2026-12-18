// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/usgs_key.hpp"

#include <QFuture>
#include <QObject>
#include <QtCore/QtLogging>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/within.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/network.hpp"

namespace mov::app {

namespace {

[[nodiscard]] UsgsKeyOutcome outcome_of(SecretStore::UsgsKeyRead read) {
  if (not read) {
    if (const auto* invalid = std::get_if<StoredSecretInvalid>(&read.error())) {
      return UsgsKeyUnusable{.storage = invalid->storage};
    }
    return UsgsKeyFailed{.error = std::move(read).error()};
  }
  std::optional<providers::ApiKey>& key = read->value;
  if (not key) {
    return UsgsKeyAbsent{.storage = read->storage};
  }
  return UsgsKeyFound{.key = *std::move(key), .storage = read->storage};
}

[[nodiscard]] UsgsKeyOutcome ended_of(Within<UsgsKeyOutcome> within) {
  if (auto* outcome = std::get_if<UsgsKeyOutcome>(&within)) {
    return std::move(*outcome);
  }
  return UsgsKeyTimedOut{};
}

}  // namespace

UsgsKeySink usgs_key_sink(providers::Network& network) {
  return [&network](providers::ApiKey key) {
    network.set_usgs_key(std::optional{std::move(key)});
    qInfo("The USGS API key is set: USGS requests carry it from now on");
  };
}

std::optional<providers::ApiKey> usgs_key_of(const UsgsKeyOutcome& outcome) {
  if (const auto* found = std::get_if<UsgsKeyFound>(&outcome)) {
    return found->key;
  }
  return std::nullopt;
}

UsgsKeyLoad load_usgs_key(const SecretStore& store, TimerSource& timers,
                          QObject& context, std::chrono::milliseconds bound,
                          UsgsKeySink on_key) {
  SecretTask<SecretStore::UsgsKeyRead> read = store.read_usgs_key();
  Bounded<UsgsKeyOutcome> waits =
      bounded(read.result.then(QtFuture::Launch::Sync, outcome_of), timers,
              context, bound);
  // Sync: on the context's thread, where `answer` finishes, before
  // `within_bound` does (within.hpp), so a key in time reaches the sink
  // before the step's end.
  QFuture<UsgsKeyOutcome> answer =
      waits.answer.then(QtFuture::Launch::Sync,
                        [on_key = std::move(on_key)](UsgsKeyOutcome outcome) {
                          if (auto key = usgs_key_of(outcome)) {
                            on_key(*std::move(key));
                          }
                          return outcome;
                        });
  return UsgsKeyLoad{
      .ended = waits.within_bound.then(QtFuture::Launch::Sync, ended_of),
      .answer = std::move(answer),
      .control = std::move(read.control)};
}

UsgsKeyStep stored_usgs_key(const SecretStore& store, TimerSource& timers,
                            QObject& context,
                            std::optional<UsgsKeyLoad>& load) {
  return [&store, &timers, &context, &load](UsgsKeySink on_key) {
    load = load_usgs_key(store, timers, context, startup_usgs_key_bound,
                         std::move(on_key));
    return QFuture<void>{load->ended};
  };
}

QFuture<void> no_usgs_key(const UsgsKeySink& /*on_key*/) {
  return QtFuture::makeReadyVoidFuture();
}

}  // namespace mov::app
