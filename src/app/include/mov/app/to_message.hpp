// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Errors as text for people (docs/gui-design.md §4.6): below the UI every
// error is a value; to_message is where one becomes a Message. The
// sentences of fetch and io errors are fetch's describe()
// (docs/providers-design.md §6.9); text from outside (a server's words, a
// file's name or contents) reaches a Message only through fetch::printable.

#include <QString>
#include <optional>
#include <span>

#include "mov/app/message.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// A fetch that failed: a station's data, a station list.
[[nodiscard]] Message to_message(const fetch::Failure& failure);
/// A file that could not be read.
[[nodiscard]] Message to_message(const io::Error& error);
/// A read on the netCDF queue that failed or threw.
[[nodiscard]] Message to_message(const ReadError& error);
/// A station-list refresh that left the list in use as it was.
[[nodiscard]] Message to_message(const providers::RefreshProblem& problem);
/// A query that is not sent (the Details panel shows why).
[[nodiscard]] Message to_message(const core::QueryProblem& problem);
/// The sentences of `message` on one line, without its details.
[[nodiscard]] QString one_line(const Message& message);
/// What threw (fetch::Thrown) as a sentence, for a message's body.
[[nodiscard]] QString thrown_sentence(fetch::Thrown thrown);
/// The settings file could not be read at startup (defaults are used).
[[nodiscard]] Message to_message(const SettingsReadError& error);
/// The settings could not be saved.
[[nodiscard]] Message to_message(const SettingsWriteError& error);
/// Stored values the app rejected and replaced by defaults: one message for
/// them all, a line of details each. nullopt when there are none.
[[nodiscard]] std::optional<Message> to_message(
    std::span<const view::SettingProblem> problems);

}  // namespace mov::app
