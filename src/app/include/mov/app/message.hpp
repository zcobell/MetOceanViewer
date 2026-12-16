// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the user reads about something that went wrong (docs/gui-design.md
// §4.6). A Message is plain text: QML shows it with Text.PlainText only
// (S10). to_message (to_message.hpp) makes one from an error value.

#include <QString>

namespace mov::app {

/// What the user reads about something that went wrong.
struct Message {
  /// What happened, in one line: a toast's or a panel's heading.
  QString title;
  /// Why, in a sentence or two.
  QString body;
  /// More for whoever asks (one item a line), or empty.
  QString details;
  friend bool operator==(const Message&, const Message&) = default;
};

}  // namespace mov::app
