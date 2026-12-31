// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include "mov/app/message.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/write_error.hpp"
#include "mov/io/error.hpp"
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
/// A file of `bytes`, if they are known.
[[nodiscard]] Message saved(const std::filesystem::path& file,
                            std::optional<std::uint64_t> bytes, bool durable);
[[nodiscard]] Message not_saved(const std::filesystem::path& file,
                                const WriteError& why);

/// Another one runs.
[[nodiscard]] Message wait_for_save();
[[nodiscard]] Message wait_for_open();

/// Whether `file` may take the place of a session with changes.
[[nodiscard]] Message ask_open(const std::filesystem::path& file);
/// Whether it may be replaced, which another program wrote since.
[[nodiscard]] Message ask_replace(const std::filesystem::path& file);

/// The layers are too large for a session.
[[nodiscard]] Message too_large();

}  // namespace mov::app::session_words
