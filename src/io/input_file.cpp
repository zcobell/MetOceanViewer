// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "input_file.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <system_error>
#include <utility>

#include "file_handle.hpp"
#include "mov/io/error.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mov::io::detail {

namespace {

std::unexpected<FileError> failure(FileOp op, const std::filesystem::path& path,
                                   std::error_code ec) {
  return std::unexpected{FileError{.op = op, .path = path, .ec = ec}};
}

// The kinds of file a file that is read can be.
enum class Kind : std::uint8_t { regular, directory, other };

std::error_code not_regular_code(Kind kind) {
  return std::make_error_code(kind == Kind::directory
                                  ? std::errc::is_a_directory
                                  : std::errc::invalid_argument);
}

// What one call to the system reads at most: ReadFile counts in 32 bits.
constexpr std::size_t max_read = std::size_t{1} << 30U;

#if defined(_WIN32)

std::error_code last_error_code() noexcept {
  return std::error_code{static_cast<int>(::GetLastError()),
                         std::system_category()};
}

#else

Kind kind_of(const struct stat& info) noexcept {
  if (S_ISREG(info.st_mode)) {
    return Kind::regular;
  }
  return S_ISDIR(info.st_mode) ? Kind::directory : Kind::other;
}

std::error_code errno_code() noexcept {
  return errno != 0 ? std::error_code{errno, std::generic_category()}
                    : std::make_error_code(std::errc::io_error);
}

#endif

}  // namespace

InputFile::InputFile(std::filesystem::path path, FileHandle handle,
                     std::uintmax_t size)
    : path_{std::move(path)},
      handle_{std::make_unique<FileHandle>(std::move(handle))},
      size_{size} {}
InputFile::InputFile(InputFile&&) noexcept = default;
InputFile& InputFile::operator=(InputFile&&) noexcept = default;
InputFile::~InputFile() = default;

#if defined(_WIN32)

std::expected<InputFile, FileError> InputFile::open(
    std::filesystem::path path) {
  // BACKUP_SEMANTICS lets a directory be opened, to be recognized and refused.
  FileHandle file{::CreateFileW(
      path.c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS,
      nullptr)};
  if (not file.is_open()) {
    return failure(FileOp::open, path, last_error_code());
  }
  BY_HANDLE_FILE_INFORMATION info{};
  if (::GetFileInformationByHandle(file.get(), &info) == 0) {
    return failure(FileOp::size, path, last_error_code());
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    return failure(FileOp::open, path, not_regular_code(Kind::directory));
  }
  if (::GetFileType(file.get()) != FILE_TYPE_DISK) {
    return failure(FileOp::open, path, not_regular_code(Kind::other));
  }
  const std::uintmax_t size =
      (static_cast<std::uintmax_t>(info.nFileSizeHigh) << 32U) |
      info.nFileSizeLow;
  return InputFile{std::move(path), std::move(file), size};
}

std::expected<std::size_t, FileError> InputFile::read(
    std::span<std::byte> out) {
  const auto wanted = static_cast<DWORD>(std::min(out.size(), max_read));
  DWORD got = 0;
  if (::ReadFile(handle_->get(), out.data(), wanted, &got, nullptr) == 0) {
    return failure(FileOp::read, path_, last_error_code());
  }
  return static_cast<std::size_t>(got);
}

#else

std::expected<InputFile, FileError> InputFile::open(
    std::filesystem::path path) {
  errno = 0;
  // O_NONBLOCK so that opening a FIFO does not wait for a writer.
  FileHandle file{::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)};
  if (not file.is_open()) {
    return failure(FileOp::open, path, errno_code());
  }
  struct stat info{};
  errno = 0;
  if (::fstat(file.get(), &info) != 0) {
    return failure(FileOp::size, path, errno_code());
  }
  if (const Kind kind = kind_of(info); kind != Kind::regular) {
    return failure(FileOp::open, path, not_regular_code(kind));
  }
  return InputFile{std::move(path), std::move(file),
                   static_cast<std::uintmax_t>(info.st_size)};
}

std::expected<std::size_t, FileError> InputFile::read(
    std::span<std::byte> out) {
  ssize_t got = -1;
  // Again after an interrupted call.
  do {
    errno = 0;
    got = ::read(handle_->get(), out.data(), std::min(out.size(), max_read));
  } while (got < 0 and errno == EINTR);
  if (got < 0) {
    return failure(FileOp::read, path_, errno_code());
  }
  return static_cast<std::size_t>(got);
}

#endif

}  // namespace mov::io::detail
