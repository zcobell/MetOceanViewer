// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Text by lines from an input that is never in memory whole, gzipped or not
// (docs/session-format.md). Private to mov::io: public only because tests
// include it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/io/error.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail {

/// Puts the input's next bytes into the buffer it is given (never empty): how
/// many, or 0 at the end of the input.
using ByteSource =
    std::function<std::expected<std::size_t, Error>(std::span<std::byte>)>;

/// The bytes of `bytes`, which must outlive the source.
[[nodiscard]] ByteSource source_of(std::span<const std::byte> bytes);

/// The lines of an input, one at a time. An input that starts with gzip's
/// magic is one gzip member, inflated as the lines are asked for; anything else
/// is the text itself.
///
/// Memory: the longest line asked for, up to its limit, and 128 KiB. The stop
/// request is polled before each piece of the input.
class LineSource {
 public:
  /// `max_text` is what all of the lines may have together, in bytes.
  LineSource(ByteSource source, std::uint64_t max_text, StopToken stop);

  /// The next line without its "\n", valid until the next call; nullopt after
  /// the last. Text after the last "\n" is a line, and no text after it is
  /// none. A line of more than `max_bytes`, its "\n" included, is ParseError
  /// `too_large`, found without reading further than that; so is text of more
  /// than `max_text`. Gzip that does not inflate, ends early or has anything
  /// after its member is `bad_gzip`.
  [[nodiscard]] std::expected<std::optional<std::string_view>, Error> next(
      std::size_t max_bytes);

  /// The number of the line that next() gave last, from 1; of the one it
  /// failed at, after an error.
  [[nodiscard]] std::size_t number() const noexcept { return number_; }

 private:
  /// Unpacks more text into text_; false at the end.
  [[nodiscard]] std::expected<bool, Error> more();
  [[nodiscard]] std::expected<bool, Error> more_plain();
  [[nodiscard]] std::expected<bool, Error> more_unpacked(GunzipPieces& gunzip);
  /// Reads the first input and tells gzip from text; false when there is none.
  [[nodiscard]] std::expected<bool, Error> start();
  /// Reads more input into input_; false at the end.
  [[nodiscard]] std::expected<bool, Error> refill();
  [[nodiscard]] std::span<const std::byte> unused_input() const {
    return std::span{input_}.subspan(input_at_, input_size_ - input_at_);
  }
  [[nodiscard]] std::unexpected<Error> too_large(std::string_view what) const;

  ByteSource source_;
  std::uint64_t max_text_;
  StopToken stop_;
  // The input that was read, of which [input_at_, input_size_) is not used yet.
  std::vector<std::byte> input_;
  std::size_t input_at_ = 0;
  std::size_t input_size_ = 0;
  bool started_ = false;
  std::optional<GunzipPieces> gunzip_{};
  std::string text_;      // unpacked, from some line given already on
  std::size_t line_ = 0;  // where the next line starts in it
  std::uint64_t unpacked_ = 0;
  std::size_t number_ = 0;
};

}  // namespace mov::io::detail
