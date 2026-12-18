// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One marked join: the keychain thread's.
void stop_keychain_thread() {
  running->thread.wait();  // gate: thread-join
}
