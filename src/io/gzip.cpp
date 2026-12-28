// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// gunzip and its opposite: the only source that includes zlib (the
// third_party_include_gate test checks it).

#include "mov/io/gzip.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

// next_in as a pointer to const: the input is never written.
#define ZLIB_CONST  // NOLINT(cppcoreguidelines-macro-usage)
#include <zlib.h>

namespace mov::io {

namespace {

// The output grows by what it holds already, from 64 KiB to 1 MiB a step: a
// small file costs no megabyte, a large one few steps.
constexpr std::size_t min_chunk = std::size_t{64} << 10;
constexpr std::size_t max_chunk = std::size_t{1} << 20;

// The input is handed to zlib 1 MiB at a time (zlib counts in uInt, and the
// stop request is polled between steps, so a step's work stays bounded).
constexpr std::size_t max_feed = std::size_t{1} << 20;
static_assert(max_feed <= std::numeric_limits<uInt>::max());

[[nodiscard]] const Bytef* zlib_in(const std::byte* p) noexcept {
  return static_cast<const Bytef*>(static_cast<const void*>(p));
}

[[nodiscard]] Bytef* zlib_out(char* p) noexcept {
  return static_cast<Bytef*>(static_cast<void*>(p));
}

// windowBits: a gzip header and trailer, never zlib's or raw deflate.
constexpr int gzip_window = 16 + MAX_WBITS;

// What zlib says when it cannot start: memory, else Z_VERSION_ERROR or
// Z_STREAM_ERROR: a zlib that does not match its header, or arguments it
// refuses. Neither is the input's fault.
void started(int status) {
  if (status == Z_MEM_ERROR) {
    throw std::bad_alloc{};
  }
  if (status != Z_OK) {
    throw std::logic_error{"zlib does not start"};
  }
}

// One gzip member's inflate state, released on every path. zlib keeps a
// pointer to the z_stream, so it stays where it is.
class InflateState {
 public:
  InflateState() { started(inflateInit2(&stream_, gzip_window)); }
  InflateState(const InflateState&) = delete;
  InflateState& operator=(const InflateState&) = delete;
  InflateState(InflateState&&) = delete;
  InflateState& operator=(InflateState&&) = delete;
  ~InflateState() { inflateEnd(&stream_); }

  [[nodiscard]] z_stream& stream() noexcept { return stream_; }
  [[nodiscard]] const z_stream& stream() const noexcept { return stream_; }

  // Inflates what the stream holds into the room it has: zlib's status. Throws
  // when the failure is not the input's: no memory, or a stream state zlib
  // calls inconsistent.
  int run() {
    const int status = inflate(&stream_, Z_NO_FLUSH);
    if (status == Z_MEM_ERROR) {
      throw std::bad_alloc{};
    }
    if (status == Z_STREAM_ERROR) {
      throw std::logic_error{"inflate: inconsistent stream state"};
    }
    return status;
  }

 private:
  z_stream stream_{};
};

// Inflates a member that is in memory whole.
class Inflater {
 public:
  explicit Inflater(std::span<const std::byte> input) : input_{input} {}

  // The bytes of the input zlib has taken.
  [[nodiscard]] std::uint64_t offset() const noexcept {
    return fed_ - state_.stream().avail_in;
  }

  [[nodiscard]] bool input_left() const noexcept {
    return state_.stream().avail_in > 0 or fed_ < input_.size();
  }

  struct Step {
    int status;
    bool filled;  // all of `room` was written: more output may be pending
  };

  // Inflates at most `room` more bytes onto the end of `out`, feeding the
  // next piece of input when zlib has none, and shrinks `out` to what was
  // written.
  Step step(std::string& out, std::size_t room) {
    z_stream& stream = state_.stream();
    if (stream.avail_in == 0 and fed_ < input_.size()) {
      const std::size_t n = std::min(input_.size() - fed_, max_feed);
      stream.next_in = zlib_in(input_.data() + fed_);
      stream.avail_in = static_cast<uInt>(n);
      fed_ += n;
    }
    const std::size_t old = out.size();
    out.resize(old + room);
    stream.next_out = zlib_out(out.data() + old);
    stream.avail_out = static_cast<uInt>(room);
    const int status = state_.run();
    const bool filled = stream.avail_out == 0;
    out.resize(old + room - stream.avail_out);
    return {.status = status, .filled = filled};
  }

 private:
  std::span<const std::byte> input_;
  std::size_t fed_ = 0;
  InflateState state_;
};

[[nodiscard]] std::unexpected<GunzipError> failure(GzipErrc code,
                                                   std::uint64_t offset) {
  return std::unexpected{
      GunzipError{GzipError{.code = code, .offset = offset}}};
}

}  // namespace

std::expected<std::string, GunzipError> gunzip(
    std::span<const std::byte> compressed, std::uintmax_t max_out,
    const StopToken& stop) {
  if (not has_gzip_magic(compressed)) {
    return failure(GzipErrc::not_gzip, 0);
  }
  // The output may reach max_out + 1 bytes: the one that proves too_large.
  const std::uintmax_t limit =
      max_out == std::numeric_limits<std::uintmax_t>::max() ? max_out
                                                            : max_out + 1;
  Inflater z{compressed};
  std::string out;
  int status = Z_OK;
  while (status != Z_STREAM_END) {
    if (stop.stop_requested()) {
      return std::unexpected{GunzipError{core::Cancelled{}}};
    }
    const std::size_t chunk = std::clamp(out.size(), min_chunk, max_chunk);
    const auto room = static_cast<std::size_t>(
        std::min<std::uintmax_t>(chunk, limit - out.size()));
    const Inflater::Step step = z.step(out, room);
    status = step.status;
    if (out.size() > max_out) {
      return failure(GzipErrc::too_large, z.offset());
    }
    if (status == Z_DATA_ERROR or status == Z_NEED_DICT) {
      return failure(GzipErrc::corrupt, z.offset());
    }
    if (status != Z_STREAM_END and not step.filled and not z.input_left()) {
      return failure(GzipErrc::truncated, z.offset());
    }
  }
  const std::uint64_t end = z.offset();
  if (end < compressed.size()) {
    const auto rest = compressed.subspan(static_cast<std::size_t>(end));
    return failure(has_gzip_magic(rest) ? GzipErrc::extra_member
                                        : GzipErrc::trailing_bytes,
                   end);
  }
  return out;
}

std::string gunzip_start(std::span<const std::byte> compressed,
                         std::size_t max_out) {
  std::string out;
  if (not has_gzip_magic(compressed)) {
    return out;
  }
  Inflater z{compressed};
  while (out.size() < max_out) {
    const Inflater::Step step =
        z.step(out, std::min(max_out - out.size(), max_chunk));
    // The end of the member, of its valid data or of the input.
    if (step.status != Z_OK or (not step.filled and not z.input_left())) {
      break;
    }
  }
  return out;
}

// ---- in pieces
// ---------------------------------------------------------------

struct GunzipPieces::State {
  InflateState inflate;
  std::uint64_t taken = 0;
  bool ended = false;
};

GunzipPieces::GunzipPieces() : state_{std::make_unique<State>()} {}
GunzipPieces::GunzipPieces(GunzipPieces&&) noexcept = default;
GunzipPieces& GunzipPieces::operator=(GunzipPieces&&) noexcept = default;
GunzipPieces::~GunzipPieces() = default;

bool GunzipPieces::ended() const noexcept { return state_->ended; }
std::uint64_t GunzipPieces::offset() const noexcept { return state_->taken; }

std::expected<GunzipPieces::Step, GzipError> GunzipPieces::step(
    std::span<const std::byte> in, std::span<char> out) {
  const auto failed = [this](GzipErrc code) {
    return std::unexpected{GzipError{.code = code, .offset = state_->taken}};
  };
  if (state_->ended) {
    if (in.empty()) {
      return Step{.taken = 0, .made = 0};
    }
    // A magic cut after its first byte is still a second member's.
    const bool magic = in.front() == gzip_magic.front() and
                       (in.size() == 1 or has_gzip_magic(in));
    return failed(magic ? GzipErrc::extra_member : GzipErrc::trailing_bytes);
  }
  z_stream& stream = state_->inflate.stream();
  const std::size_t offered = std::min(in.size(), max_feed);
  const std::size_t room = std::min(out.size(), max_chunk);
  stream.next_in = zlib_in(in.data());
  stream.avail_in = static_cast<uInt>(offered);
  stream.next_out = zlib_out(out.data());
  stream.avail_out = static_cast<uInt>(room);
  const int status = state_->inflate.run();
  const Step step{.taken = offered - stream.avail_in,
                  .made = room - stream.avail_out};
  state_->taken += step.taken;
  switch (status) {
    case Z_STREAM_END:
      state_->ended = true;
      return step;
    case Z_OK:
    case Z_BUF_ERROR:  // nothing to do with what it was given
      return step;
    default:  // Z_DATA_ERROR, Z_NEED_DICT
      return failed(GzipErrc::corrupt);
  }
}

namespace {

// Level 1: a session is numbers in text, of which level 6 makes a file that is
// 6 % smaller in five times the time (measured on a model's water levels).
constexpr int deflate_level = Z_BEST_SPEED;

class DeflateState {
 public:
  DeflateState() {
    constexpr int memory_level = 8;  // zlib's default
    started(deflateInit2(&stream_, deflate_level, Z_DEFLATED, gzip_window,
                         memory_level, Z_DEFAULT_STRATEGY));
  }
  DeflateState(const DeflateState&) = delete;
  DeflateState& operator=(const DeflateState&) = delete;
  DeflateState(DeflateState&&) = delete;
  DeflateState& operator=(DeflateState&&) = delete;
  ~DeflateState() { deflateEnd(&stream_); }

  [[nodiscard]] z_stream& stream() noexcept { return stream_; }

 private:
  z_stream stream_{};
};

}  // namespace

struct GzipSink::State {
  explicit State(Out o) : out{std::move(o)} {}

  // Deflates what the stream holds and hands over each full buffer, and with
  // Z_FINISH the rest. False once `out` has said stop.
  bool run(int flush) {
    z_stream& stream = deflate.stream();
    int status = Z_OK;
    do {
      stream.next_out = zlib_out(buffer.data());
      stream.avail_out = static_cast<uInt>(buffer.size());
      status = ::deflate(&stream, flush);
      if (status == Z_STREAM_ERROR) {
        throw std::logic_error{"deflate: inconsistent stream state"};
      }
      const std::size_t made = buffer.size() - stream.avail_out;
      go_on =
          go_on and (made == 0 or out(std::string_view{buffer.data(), made}));
    } while (go_on and stream.avail_out == 0 and status != Z_STREAM_END);
    return go_on;
  }

  Out out;
  DeflateState deflate;
  std::vector<char> buffer = std::vector<char>(min_chunk);
  bool go_on = true;
};

GzipSink::GzipSink(Out out) : state_{std::make_unique<State>(std::move(out))} {}
GzipSink::~GzipSink() = default;

bool GzipSink::write(std::string_view text) {
  z_stream& stream = state_->deflate.stream();
  // One piece at a time: zlib counts in uInt.
  while (state_->go_on and not text.empty()) {
    const std::string_view piece = text.substr(0, max_feed);
    text.remove_prefix(piece.size());
    stream.next_in =
        static_cast<const Bytef*>(static_cast<const void*>(piece.data()));
    stream.avail_in = static_cast<uInt>(piece.size());
    static_cast<void>(state_->run(Z_NO_FLUSH));
  }
  return state_->go_on;
}

bool GzipSink::finish() { return state_->go_on and state_->run(Z_FINISH); }

namespace {

[[nodiscard]] std::string_view gzip_reason(GzipErrc code) noexcept {
  switch (code) {
    case GzipErrc::not_gzip:
      return "not gzip";
    case GzipErrc::corrupt:
      return "corrupt gzip stream";
    case GzipErrc::truncated:
      return "truncated gzip stream";
    case GzipErrc::extra_member:
      return "a second gzip member";
    case GzipErrc::trailing_bytes:
      return "bytes after the gzip member";
    case GzipErrc::too_large:
      break;
  }
  return "inflates past the limit";
}

}  // namespace

Error gunzip_error(const GunzipError& e) {
  return std::visit(
      core::Overloaded{
          [](core::Cancelled c) -> Error { return c; },
          [](const GzipError& g) -> Error {
            return ParseError::make(
                g.code == GzipErrc::too_large ? ParseErrc::too_large
                                              : ParseErrc::bad_gzip,
                {.line = 1, .column = static_cast<std::size_t>(g.offset)},
                gzip_reason(g.code));
          }},
      e);
}

}  // namespace mov::io
