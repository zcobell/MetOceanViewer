// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <private/qabstractanimation_p.h>

namespace mov::test {

/// While this exists, every tick of Qt's animation timer is 4 ms long, however
/// long it took: a machine that stalls does not carry an animation from its
/// start to its end. Qt's own means for tests (QUnifiedTimer).
class SlowMotion {
 public:
  SlowMotion() { QUnifiedTimer::instance()->setSpeedModifier(0.25); }
  ~SlowMotion() { QUnifiedTimer::instance()->setSpeedModifier(1.0); }
  SlowMotion(const SlowMotion&) = delete;
  SlowMotion& operator=(const SlowMotion&) = delete;
  SlowMotion(SlowMotion&&) = delete;
  SlowMotion& operator=(SlowMotion&&) = delete;
};

}  // namespace mov::test
