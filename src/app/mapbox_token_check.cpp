// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mapbox_token_check.hpp"

#include <QMetaObject>
#include <utility>

#include "mov/app/mapbox_token.hpp"

namespace mov::app {

void OfflineMapboxTokenCheck::check(const MapboxToken& /*token*/, Done done) {
  // Answered later, as a real check is.
  QMetaObject::invokeMethod(
      this, [done = std::move(done)] { done(MapboxVerdict::unverified); },
      Qt::QueuedConnection);
}

}  // namespace mov::app
