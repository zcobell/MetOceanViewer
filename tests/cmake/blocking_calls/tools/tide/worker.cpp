// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Another tool may not.
void run() {
  std::thread tool_worker{[] {}};
  tool_worker.join();
}
