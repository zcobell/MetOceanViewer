// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/detail/line_source.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/cancelled.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/error.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/read_limits.hpp"

namespace mov::io::detail {

namespace {

constexpr std::size_t piece_bytes = std::size_t{1} << 16;

}  // namespace

ByteSource source_of(std::span<const std::byte> bytes) {
  return [rest = bytes](std::span<std::byte> out) mutable
             -> std::expected<std::size_t, Error> {
    const auto piece = rest.first(std::min(rest.size(), out.size()));
    std::ranges::copy(piece, out.begin());
    rest = rest.subspan(piece.size());
    return piece.size();
  };
}

LineSource::LineSource(ByteSource source, std::uint64_t max_text,
                       StopToken stop)
    : source_{std::move(source)},
      max_text_{max_text},
      stop_{std::move(stop)},
      input_(piece_bytes) {}

std::unexpected<Error> LineSource::too_large(std::string_view what) const {
  return fail(ParseError::make(ParseErrc::too_large, {.line = number_}, what));
}

std::expected<bool, Error> LineSource::refill() {
  if (stop_.stop_requested()) {
    return fail(core::Cancelled{});
  }
  auto got = source_(input_);
  if (not got) {
    return std::unexpected{std::move(got).error()};
  }
  input_at_ = 0;
  input_size_ = *got;
  return *got > 0;
}

std::expected<bool, Error> LineSource::start() {
  started_ = true;
  auto got = refill();
  if (not got or not *got) {
    return got;
  }
  if (input_size_ < gzip_magic.size()) {  // the magic may come in two reads
    auto rest = source_(std::span{input_}.subspan(input_size_));
    if (not rest) {
      return std::unexpected{std::move(rest).error()};
    }
    input_size_ += *rest;
  }
  if (has_gzip_magic(std::span{input_}.first(input_size_))) {
    gunzip_.emplace();
  }
  return true;
}

std::expected<bool, Error> LineSource::more() {
  if (not started_) {
    auto got = start();
    if (not got or not *got) {
      return got;
    }
  }
  return gunzip_ ? more_unpacked(*gunzip_) : more_plain();
}

std::expected<bool, Error> LineSource::more_plain() {
  if (input_at_ == input_size_) {
    auto got = refill();
    if (not got or not *got) {
      return got;
    }
  }
  const std::span<const std::byte> piece = unused_input();
  text_.append(static_cast<const char*>(static_cast<const void*>(piece.data())),
               piece.size());
  input_at_ = input_size_;
  unpacked_ += piece.size();
  return true;
}

std::expected<bool, Error> LineSource::more_unpacked(GunzipPieces& gunzip) {
  // Until something is unpacked: a piece of input need not give any text.
  while (true) {
    const std::size_t old = text_.size();
    text_.resize(old + piece_bytes);
    const auto step =
        gunzip.step(unused_input(), std::span{text_}.subspan(old));
    text_.resize(old + (step ? step->made : 0));
    if (not step) {
      return std::unexpected{gunzip_error(step.error())};
    }
    input_at_ += step->taken;
    unpacked_ += step->made;
    if (step->made > 0) {
      return true;
    }
    if (input_at_ < input_size_) {
      continue;
    }
    auto got = refill();
    if (not got) {
      return got;
    }
    if (not *got) {
      if (gunzip.ended()) {
        return false;
      }
      return std::unexpected{gunzip_error(
          GzipError{.code = GzipErrc::truncated, .offset = gunzip.offset()})};
    }
  }
}

std::expected<std::optional<std::string_view>, Error> LineSource::next(
    std::size_t max_bytes) {
  ++number_;
  std::size_t searched = line_;
  while (true) {
    const std::size_t end = text_.find('\n', searched);
    const bool found = end != std::string::npos;
    if ((found ? end + 1 : text_.size()) - line_ > max_bytes) {
      return too_large("a line of more than " + std::to_string(max_bytes) +
                       " bytes");
    }
    if (found) {
      const std::size_t start = std::exchange(line_, end + 1);
      return std::string_view{text_}.substr(start, end - start);
    }
    // The lines given are dropped here and not one by one: a piece may hold
    // thousands of them.
    text_.erase(0, std::exchange(line_, 0));
    searched = text_.size();
    const auto got = more();
    if (not got) {
      return std::unexpected{got.error()};
    }
    if (unpacked_ > max_text_) {
      return too_large("more than " + std::to_string(max_text_) +
                       " bytes of text");
    }
    if (not *got) {
      if (text_.empty()) {
        --number_;
        return std::nullopt;
      }
      line_ = text_.size();
      return std::string_view{text_};
    }
  }
}

}  // namespace mov::io::detail
