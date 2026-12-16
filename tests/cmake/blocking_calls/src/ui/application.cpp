// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The application's one event loop is its marked exec(); an unmarked one is
// not allowed, even here.
int run_event_loop() {
  return QGuiApplication::exec();  // gate: event-loop
}
int second_loop() { return QGuiApplication::exec(); }
