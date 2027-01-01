// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include "mov/app/message.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/write_error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"

// What is told of a session's file. Whatever comes from a file or its name is
// made plain (fetch::printable).

namespace mov::app::session_words {

/// The most lines that lost() gives; it counts the rest.
inline constexpr std::size_t most_lines = 100;

/// What of the file is not in the session that was opened from it, a line each,
/// in a time that is linear in their number. A file can have a million.
[[nodiscard]] QString lost(std::span<const io::Warning> warnings);

[[nodiscard]] Message opening(const std::filesystem::path& file);
[[nodiscard]] Message opened(const std::filesystem::path& file);
/// `lost` is lost()'s.
[[nodiscard]] Message opened_in_part(const std::filesystem::path& file,
                                     const QString& lost);
[[nodiscard]] Message not_opened(const std::filesystem::path& file,
                                 const ReadError& why);

[[nodiscard]] Message saving(const std::filesystem::path& file);
struct SavedFile {
  /// Its size, if that is known.
  std::optional<std::uint64_t> bytes;
  bool durable;
  /// names_of() the answers that had no room.
  QStringList left_out;
};
[[nodiscard]] Message saved(const std::filesystem::path& file,
                            const SavedFile& how);
/// The names of the stations of `answers`, each once.
[[nodiscard]] QStringList names_of(std::span<const io::SessionAnswer> answers);
[[nodiscard]] Message not_saved(const std::filesystem::path& file,
                                const WriteError& why);

/// Another one runs.
[[nodiscard]] Message wait_for_save();
[[nodiscard]] Message wait_for_open();

/// Whether `file` may take the place of a session that has changes, or to which
/// `files` files are still being added; one of the two at least.
[[nodiscard]] Message ask_open(const std::filesystem::path& file, bool changed,
                               std::size_t files);
/// Whether it may be replaced, which another program wrote since.
[[nodiscard]] Message ask_replace(const std::filesystem::path& file);

/// No session can hold the layer called `name`.
[[nodiscard]] Message no_session_holds(const QString& name,
                                       const io::FormatError& why);
/// The layers are too large for a session together.
[[nodiscard]] Message too_large();

}  // namespace mov::app::session_words
