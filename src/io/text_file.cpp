// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/text_file.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>

#include "input_file.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io {

namespace {

// How much is read before the stop is asked again: some milliseconds of a slow
// disk.
constexpr std::size_t bytes_per_stop_poll = std::size_t{4} * 1024 * 1024;

// Reads a file that is open. Without `prefix` all of it, unless it is over the
// limit; with it the first bytes, whatever the size.
std::expected<std::string, Error> read_open_file(
    const std::filesystem::path& path, const ReadContext& ctx,
    std::optional<std::uintmax_t> prefix) {
  auto file = detail::InputFile::open(path);
  if (not file) {
    return std::unexpected{Error{std::move(file).error()}};
  }
  std::uintmax_t size = file->size();
  if (prefix) {
    size = std::min(size, *prefix);
  } else if (size > ctx.limits.max_text_bytes) {
    return std::unexpected{Error{
        FileError{.op = FileOp::size,
                  .path = path,
                  .ec = std::make_error_code(std::errc::file_too_large)}}};
  }
  std::string content(static_cast<std::size_t>(size), '\0');
  // A loop with a word: a read may give less than asked for.
  std::size_t total = 0;
  while (total < content.size()) {
    if (ctx.stop.stop_requested()) {
      return std::unexpected{Error{Cancelled{}}};
    }
    const std::span rest = std::span{content}.subspan(total);
    const auto got = file->read(std::as_writable_bytes(
        rest.first(std::min(rest.size(), bytes_per_stop_poll))));
    if (not got) {
      return std::unexpected{Error{got.error()}};
    }
    if (*got == 0) {
      break;  // shrunk while read
    }
    total += *got;
  }
  content.resize(total);
  return content;
}

}  // namespace

std::expected<std::string, Error> read_text_file(
    const std::filesystem::path& path, const ReadContext& ctx) {
  return read_open_file(path, ctx, std::nullopt);
}

std::expected<FilePrefix, Error> read_file_prefix(
    const std::filesystem::path& path, std::size_t max_bytes) {
  // One byte more than asked for says whether the file goes on.
  auto bytes = read_open_file(path, ReadContext{},
                              std::uintmax_t{max_bytes} + std::uintmax_t{1});
  if (not bytes) {
    return std::unexpected{std::move(bytes).error()};
  }
  const bool whole = bytes->size() <= max_bytes;
  bytes->resize(std::min(bytes->size(), max_bytes));
  return FilePrefix{.bytes = *std::move(bytes), .whole_file = whole};
}

void remove_abandoned_writes(const std::filesystem::path& path) noexcept {
  detail::remove_stale_temps(path, std::chrono::days{1});
}

}  // namespace mov::io
