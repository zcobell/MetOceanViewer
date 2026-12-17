// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/usgs_key.hpp"

#include <QFuture>
#include <QtCore/QtLogging>
#include <optional>
#include <utility>

#include "mov/providers/api_key.hpp"
#include "mov/providers/network.hpp"

namespace mov::app {

UsgsKeySink usgs_key_sink(providers::Network& network) {
  return [&network](providers::ApiKey key) {
    network.set_usgs_key(std::optional{std::move(key)});
    qInfo("The USGS API key is set: USGS requests carry it from now on");
  };
}

QFuture<void> no_usgs_key(const UsgsKeySink& /*on_key*/) {
  return QtFuture::makeReadyVoidFuture();
}

}  // namespace mov::app
