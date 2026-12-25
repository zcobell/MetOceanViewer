// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::io {

/// What a writer tells about the file it wrote.
struct FileWritten {
  /// What the file does not hold as the data had it.
  std::vector<Warning> warnings{};
  /// Syncing the file's directory after the rename failed: the file is in
  /// place and whole, but may not survive a crash (target_replaced).
  std::optional<FileError> not_durable{};
  friend bool operator==(const FileWritten&, const FileWritten&) = default;
};

/// `written`, the end of an atomic write, with the writer's `warnings`. An
/// error that came after the rename is a file that was written, not a failure.
[[nodiscard]] inline std::expected<FileWritten, Error> file_written(
    std::expected<void, Error> written, std::vector<Warning> warnings = {}) {
  if (written) {
    return FileWritten{.warnings = std::move(warnings)};
  }
  if (target_replaced(written.error())) {
    return FileWritten{
        .warnings = std::move(warnings),
        .not_durable = std::get<FileError>(std::move(written).error())};
  }
  return std::unexpected{std::move(written).error()};
}

}  // namespace mov::io
