// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Keys held down, as each platform tells of them (docs/gui-design.md §6.4,
// checklist item 3): a control that acts at once acts once.

#include <qpa/qwindowsysteminterface.h>

#include <QEvent>
#include <QObject>
#include <QString>
#include <Qt>
#include <array>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test {

/// What comes between a held key's first press and its last release.
enum class KeyRepeat {
  presses,               ///< Windows and macOS: another press, and another
  releases_and_presses,  ///< X11 and Wayland: a release and a press, each time
};
inline constexpr std::array key_repeats{KeyRepeat::presses,
                                        KeyRepeat::releases_and_presses};

/// Holds `key` down for three repeats, then lets it go.
inline void hold(QuickHarness& harness, const ActivationKey& key,
                 KeyRepeat repeat) {
  constexpr int repeats = 3;
  const QString text = QString::fromLatin1(key.text);
  if (repeat == KeyRepeat::presses) {
    harness.hold_key(key.key, key.modifiers, text, repeats);
    return;
  }
  const auto send = [&](QEvent::Type type, bool repeated) {
    static_cast<void>(QWindowSystemInterface::handleKeyEvent<
                      QWindowSystemInterface::SynchronousDelivery>(
        &harness.window(), type, key.key, key.modifiers, text, repeated));
  };
  send(QEvent::KeyPress, false);
  for (int i = 0; i < repeats; ++i) {
    send(QEvent::KeyRelease, true);
    send(QEvent::KeyPress, true);
  }
  send(QEvent::KeyRelease, false);
}

/// Each of the activation_keys, held down, clicks the focused control once
/// (`root`'s counter).
inline void check_held_keys_press_once(QuickHarness& harness,
                                       const QObject& root) {
  for (const KeyRepeat repeat : key_repeats) {
    for (const ActivationKey& key : activation_keys) {
      INFO("key " << key.name << ", repeats with releases "
                  << (repeat == KeyRepeat::releases_and_presses));
      const int before = clicks(root);
      hold(harness, key, repeat);
      CHECK(clicks(root) == before + 1);
    }
  }
}

}  // namespace mov::test
