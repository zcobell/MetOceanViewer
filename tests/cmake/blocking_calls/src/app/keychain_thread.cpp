// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The marked join is allowed here, an unmarked one is not.
void stop_keychain_thread() {
  running->thread.wait();  // gate: thread-join
  other->thread.wait();
}
