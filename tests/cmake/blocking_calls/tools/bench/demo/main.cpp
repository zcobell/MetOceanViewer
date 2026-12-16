// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A benchmark's main() may run the event loop in its marked call, and
// nothing else.
int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  QCoreApplication::sendPostedEvents();
  return app.exec();  // gate: event-loop
}
int demo_second_loop() { return QGuiApplication::exec(); }
