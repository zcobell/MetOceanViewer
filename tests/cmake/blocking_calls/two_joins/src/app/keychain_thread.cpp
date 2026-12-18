// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Two marked joins: the second marker must not exempt a second join.
void stop_keychain_thread() {
  running->thread.wait();  // gate: thread-join
  again->thread.wait();    // gate: thread-join
}
