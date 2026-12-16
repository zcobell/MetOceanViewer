// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Errors as text for people (docs/gui-design.md §4.6): below the UI every
// error is a value; to_message is where one becomes a Message. The
// sentences of fetch and io errors are fetch's describe()
// (docs/providers-design.md §6.9); text from outside (a server's words, a
// file's name or contents) reaches a Message only through fetch::printable.
// A Message is plain text: QML shows it with Text.PlainText only (S10).

#include <QString>
#include <span>

#include "mov/app/netcdf_queue.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/view/settings.hpp"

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

/// A fetch that failed: a station's data, a station list.
[[nodiscard]] Message to_message(const fetch::Failure& failure);
/// A file that could not be read.
[[nodiscard]] Message to_message(const io::Error& error);
/// A read on the netCDF queue that failed or threw.
[[nodiscard]] Message to_message(const ReadError& error);
/// A station-list refresh that left the list in use as it was.
[[nodiscard]] Message to_message(const providers::RefreshProblem& problem);
/// A query that is not sent (the Query tab shows it).
[[nodiscard]] Message to_message(const core::QueryProblem& problem);
/// The settings file could not be read at startup (defaults are used).
[[nodiscard]] Message to_message(const SettingsReadError& error);
/// The settings could not be saved.
[[nodiscard]] Message to_message(const SettingsWriteError& error);
/// Stored settings the app did not use: one message for them all, one line
/// of details for each problem worth telling (view::worth_telling).
[[nodiscard]] Message to_message(
    std::span<const view::SettingProblem> problems);

}  // namespace mov::app
