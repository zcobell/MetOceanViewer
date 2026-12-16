// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The stall monitor's own thread may pause.
void start() {
  std::thread watcher{[] { std::this_thread::sleep_for(100ms); }};
  watcher.join();
}
