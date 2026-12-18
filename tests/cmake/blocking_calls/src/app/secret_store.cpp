// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The marker counts only in keychain_thread.cpp.
void join_elsewhere() { worker.wait(); }  // gate: thread-join
