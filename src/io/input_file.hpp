// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Reading a file piece by piece. Private to mov::io.

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>

#include "mov/io/error.hpp"

namespace mov::io::detail {

// file_handle.hpp stays out of here: it brings windows.h, whose macros (near
// and far, for two) break the headers after it.
class FileHandle;

/// A regular file, open for reading. Its size and its kind are asked of the
/// open file, not of its name: what is checked is what is read.
class InputFile {
 public:
  /// A directory or any other kind of file is a FileOp::open error. Never
  /// waits for another program (a FIFO).
  [[nodiscard]] static std::expected<InputFile, FileError> open(
      std::filesystem::path path);

  InputFile(const InputFile&) = delete;
  InputFile& operator=(const InputFile&) = delete;
  InputFile(InputFile&&) noexcept;
  InputFile& operator=(InputFile&&) noexcept;
  ~InputFile();

  /// The size when it was opened.
  [[nodiscard]] std::uintmax_t size() const noexcept { return size_; }

  /// Reads the next bytes into `out`, at most its size: how many were read, 0
  /// at the end of the file (or for an empty `out`).
  [[nodiscard]] std::expected<std::size_t, FileError> read(
      std::span<std::byte> out);

 private:
  InputFile(std::filesystem::path path, FileHandle handle, std::uintmax_t size);

  std::filesystem::path path_;
  std::unique_ptr<FileHandle> handle_;
  std::uintmax_t size_;
};

}  // namespace mov::io::detail
