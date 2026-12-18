// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/key_file.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/error.hpp"

#if !defined(_WIN32)
#include "file_handle.hpp"
#endif

#if defined(_WIN32)
#include <fstream>
#include <ios>
#include <iterator>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mov::io {

namespace {

std::unexpected<KeyFileError> fail(KeyFileErrc code,
                                   std::error_code error = {}) {
  return std::unexpected{KeyFileError{.code = code, .error = error}};
}

std::string trimmed(std::string_view text) {
  return std::string{core::ascii::trim(text)};
}

#if defined(_WIN32)

// Windows has no mode bits to check: the file's ACL is the user's to set.
std::expected<std::string, KeyFileError> read_checked(
    const std::filesystem::path& path) {
  std::error_code ec;
  const auto status = std::filesystem::status(path, ec);
  if (ec) {
    return fail(KeyFileErrc::cannot_read, ec);
  }
  if (not std::filesystem::is_regular_file(status)) {
    return fail(KeyFileErrc::not_regular);
  }
  const auto size = std::filesystem::file_size(path, ec);
  if (ec) {
    return fail(KeyFileErrc::cannot_read, ec);
  }
  if (size > max_key_file_bytes) {
    return fail(KeyFileErrc::too_large);
  }
  std::ifstream in{path, std::ios::binary};
  if (not in) {
    return fail(KeyFileErrc::cannot_read,
                std::make_error_code(std::errc::permission_denied));
  }
  // At most one byte past the limit: a file that grew since the size
  // check is caught, not read whole.
  std::string text(max_key_file_bytes + 1, '\0');
  in.read(text.data(), static_cast<std::streamsize>(text.size()));
  if (in.bad()) {
    return fail(KeyFileErrc::cannot_read,
                std::make_error_code(std::errc::io_error));
  }
  text.resize(static_cast<std::size_t>(in.gcount()));
  if (text.size() > max_key_file_bytes) {
    return fail(KeyFileErrc::too_large);
  }
  return trimmed(text);
}

#else

std::error_code from_errno() noexcept {
  return std::error_code{errno, std::generic_category()};
}

// The checks are made on the open descriptor (fstat), so the file read is
// the file checked. O_NONBLOCK keeps a FIFO from blocking the open.
std::expected<std::string, KeyFileError> read_checked(
    const std::filesystem::path& path) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open(2)
  const detail::FileHandle fd{
      ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};
  if (not fd.is_open()) {
    return fail(KeyFileErrc::cannot_read, from_errno());
  }
  struct stat info{};
  if (::fstat(fd.get(), &info) != 0) {
    return fail(KeyFileErrc::cannot_read, from_errno());
  }
  if (not S_ISREG(info.st_mode)) {
    return fail(KeyFileErrc::not_regular);
  }
  if ((info.st_mode & (S_IRGRP | S_IROTH)) != 0) {
    return fail(KeyFileErrc::readable_by_others);
  }
  if ((info.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
    return fail(KeyFileErrc::writable_by_others);
  }
  if (std::cmp_greater(info.st_size, max_key_file_bytes)) {
    return fail(KeyFileErrc::too_large);
  }
  std::string text(max_key_file_bytes + 1, '\0');
  std::size_t length = 0;
  while (length < text.size()) {
    const auto n = ::read(fd.get(), text.data() + length, text.size() - length);
    if (n < 0 and errno == EINTR) {
      continue;
    }
    if (n < 0) {
      return fail(KeyFileErrc::cannot_read, from_errno());
    }
    if (n == 0) {
      break;
    }
    length += static_cast<std::size_t>(n);
  }
  if (length > max_key_file_bytes) {
    return fail(KeyFileErrc::too_large);  // it grew after the fstat
  }
  return trimmed(std::string_view{text}.substr(0, length));
}

#endif

}  // namespace

std::expected<std::string, KeyFileError> read_key_file(
    const std::filesystem::path& path) {
  return read_checked(path);
}

namespace {

// A temporary file of an atomic write (detail::temp_path_for:
// ".mov-<16 hex digits>.tmp").
bool is_atomic_temp_name(const std::string& name) {
  constexpr std::string_view prefix = ".mov-";
  constexpr std::string_view suffix = ".tmp";
  constexpr std::size_t digits = 16;
  return name.size() == prefix.size() + digits + suffix.size() and
         name.starts_with(prefix) and name.ends_with(suffix) and
         std::ranges::all_of(
             std::string_view{name}.substr(prefix.size(), digits), [](char c) {
               return core::ascii::is_digit(c) or (c >= 'a' and c <= 'f');
             });
}

// Removes the temporary files of key-file writes in `dir` that a crash left
// (each may hold a secret), when older than a minute: a younger one may
// belong to a write in progress in another process. Best effort.
void sweep_stale_temps(const std::filesystem::path& dir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const auto cutoff =
      fs::file_time_type::clock::now() - std::chrono::minutes{1};
  for (fs::directory_iterator it{dir, ec}, end; not ec and it != end;
       it.increment(ec)) {
    std::error_code entry_ec;
    if (not is_atomic_temp_name(it->path().filename().string()) or
        not it->is_regular_file(entry_ec) or
        it->last_write_time(entry_ec) > cutoff or entry_ec) {
      continue;
    }
    fs::remove(it->path(), entry_ec);
  }
}

}  // namespace

std::expected<KeyFileWritten, FileError> write_key_file(
    const std::filesystem::path& path, std::string_view text) {
  return detail::write_key_file(path, text, {});
}

std::expected<KeyFileWritten, FileError> detail::write_key_file(
    const std::filesystem::path& path, std::string_view text,
    const FaultInjector& fault) {
  if (text.size() + 1 > max_key_file_bytes) {
    return std::unexpected{
        FileError{.op = FileOp::write,
                  .path = path,
                  .ec = std::make_error_code(std::errc::file_too_large)}};
  }
  sweep_stale_temps(path.parent_path().empty() ? std::filesystem::path{"."}
                                               : path.parent_path());
  auto written = detail::write_private_text_atomic(
      path,
      [text](std::ostream& out) -> detail::TextBodyResult {
        out << text << '\n';
        return {};
      },
      fault);
  if (written) {
    return KeyFileWritten{};
  }
  // The body cannot fail and nothing stops the write: every error is a
  // file's.
  auto* file = std::get_if<FileError>(&written.error());
  if (file == nullptr) {
    return std::unexpected{
        FileError{.op = FileOp::write,
                  .path = path,
                  .ec = std::make_error_code(std::errc::io_error)}};
  }
  // After the rename: the file holds the text.
  if (file->op == FileOp::fsync_dir) {
    return KeyFileWritten{.not_durable = std::move(*file)};
  }
  return std::unexpected{std::move(*file)};
}

}  // namespace mov::io
