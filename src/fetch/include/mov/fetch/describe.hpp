// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Errors, unit labels and warnings of io and fetch as English sentences:
// the one place where those values become text (core-design.md section
// 2.12), for both edges. The app shows them through providers; the CLI adds
// only its stable tokens, the file a message is about and its JSON form
// (src/cli/describe.cpp). Every function is total over its type: variants
// are visited, and every enumerator has a row in a table whose order is
// checked at compile time. Text that came from outside (a server's
// message, a file's contents or name) reaches a sentence only through
// printable().

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::fetch {

/// `text` made safe to print in a terminal or a plain-text label:
/// well-formed UTF-8 is kept, except that a C0 control or DEL becomes
/// `\xNN`, a C1 control or a bidirectional mark, embedding, override or
/// isolate (U+061C, U+200E, U+200F, U+202A-U+202E, U+2066-U+2069)
/// `\u{NNNN}`, every byte that is not part of well-formed UTF-8 `\xNN`,
/// and a backslash `\\`, so no text can pass for one of these escapes.
/// The UI still shows the result as plain text only (Text.PlainText,
/// docs/providers-design.md section 6.11).
[[nodiscard]] std::string printable(std::string_view text);

/// A path as printable text (its generic UTF-8 form).
[[nodiscard]] std::string printable_path(const std::filesystem::path& path);

/// An io error as a sentence. FileError and NcError name the file they
/// carry (names_file); the others say nothing of a file (the caller may
/// prefix one).
[[nodiscard]] std::string describe(const io::Error& error);
/// Whether describe(error) names a file itself: a FileError always, an
/// NcError when it carries one.
[[nodiscard]] bool names_file(const io::Error& error) noexcept;
/// A fetch error: io's alternatives as above, fetch's own naming the
/// origin where there is one.
[[nodiscard]] std::string describe(const Error& error);
/// "<unit>: <error>", or the error alone when no unit caused it.
[[nodiscard]] std::string describe(const Failure& failure);
[[nodiscard]] std::string describe(const UnitLabel& unit);
/// "<what happened>[: <subject>][ (count N)]".
[[nodiscard]] std::string describe(const io::Warning& warning);
[[nodiscard]] std::string describe(const Warning& warning);

/// The phrase of each enumerator, for the messages above and for the tests
/// that check every one is distinct and non-empty.
[[nodiscard]] std::string_view phrase(io::FileOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::ParseErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::NcOp op) noexcept;
[[nodiscard]] std::string_view phrase(io::WrapperFault fault) noexcept;
[[nodiscard]] std::string_view phrase(io::FormatErrc code) noexcept;
[[nodiscard]] std::string_view phrase(io::WarningCode code) noexcept;

/// The number of enumerators of E (its table's rows), so a test can walk
/// every one.
template <class E>
[[nodiscard]] std::size_t enumerator_count() noexcept;
template <>
std::size_t enumerator_count<io::FileOp>() noexcept;
template <>
std::size_t enumerator_count<io::ParseErrc>() noexcept;
template <>
std::size_t enumerator_count<io::NcOp>() noexcept;
template <>
std::size_t enumerator_count<io::WrapperFault>() noexcept;
template <>
std::size_t enumerator_count<io::FormatErrc>() noexcept;
template <>
std::size_t enumerator_count<io::WarningCode>() noexcept;

}  // namespace mov::fetch
