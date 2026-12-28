// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/overlap_trial.hpp"

namespace mov::app {

OverlapTrial::~OverlapTrial() = default;

void OverlapTrial::setVersion(Version version) {
  if (version != version_) {
    version_ = version;
    Q_EMIT versionChanged();
  }
}

void OverlapTrial::setOpensOn(OpensOn opensOn) {
  if (opensOn != opens_on_) {
    opens_on_ = opensOn;
    Q_EMIT opensOnChanged();
  }
}

}  // namespace mov::app
