// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The application's main() calls ui::run_application, which runs the loop.
int main(int argc, char* argv[]) {
  QGuiApplication app(argc, argv);
  return app.exec();
}
