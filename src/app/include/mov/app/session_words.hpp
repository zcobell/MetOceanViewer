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

/// A session's file as the user is told of it: without its folder.
[[nodiscard]] QString name_of(const std::filesystem::path& file);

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
/// The save was told to stop, and has not yet.
[[nodiscard]] Message cancelling();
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

/// Why what the user chose is no file that a session can be in.
enum class NoFile : std::uint8_t {
  /// It is not on this computer.
  elsewhere,
  /// Its name is no text.
  no_text
};
[[nodiscard]] Message not_opened(NoFile why);
[[nodiscard]] Message not_saved(NoFile why);

/// No session can hold the layer called `name`.
[[nodiscard]] Message no_session_holds(const QString& name,
                                       const io::FormatError& why);
/// The layers are too large for a session together.
[[nodiscard]] Message too_large();

}  // namespace mov::app::session_words
