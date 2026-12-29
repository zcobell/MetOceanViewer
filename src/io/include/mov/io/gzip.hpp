// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/cancelled.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"

/// gzip (docs/harmonics-engine.md section 6.5, docs/providers-design.md
/// sections 4.2 and 4.10, docs/session-format.md): NDBC's `.txt.gz` files,
/// gzipped harmonics files and sessions. zlib is private to the implementation
/// (src/io/gzip.cpp is the only source that includes it).
namespace mov::io {

/// The two bytes every gzip member starts with (RFC 1952 section 2.3.1).
inline constexpr std::array<std::byte, 2> gzip_magic{std::byte{0x1F},
                                                     std::byte{0x8B}};

/// Whether `bytes` starts with the gzip magic. A body is inflated by what
/// it is, not by its URL or Content-Type: NDBC serves `.txt.gz` files as
/// application/x-gzip without Content-Encoding, while a body that Qt already
/// inflated (Content-Encoding) or a `.txt` file is text.
[[nodiscard]] constexpr bool has_gzip_magic(
    std::span<const std::byte> bytes) noexcept {
  return bytes.size() >= gzip_magic.size() and bytes[0] == gzip_magic[0] and
         bytes[1] == gzip_magic[1];
}

/// Why a gzip body does not inflate.
enum class GzipErrc : std::uint8_t {
  /// The input does not start with the gzip magic (the empty input too).
  not_gzip,
  /// zlib refused the stream: a bad header, invalid deflate data, or a CRC
  /// or length trailer that does not match the data.
  corrupt,
  /// The input ended before the member did.
  truncated,
  /// Another gzip member follows the first. Every NDBC file measured is one
  /// member (16 counted, of every era and kind, section 1.3), so a second
  /// member is refused rather than concatenated.
  extra_member,
  /// Bytes after the member that are not a gzip member.
  trailing_bytes,
  /// The output would exceed the caller's cap (a decompression bomb, or
  /// just a file larger than allowed). No more than cap + 1 bytes were ever
  /// allocated for it.
  too_large,
};

/// A gzip failure and the offset into the compressed input where it was
/// found (for `too_large`, the input consumed when the cap was passed; for
/// `extra_member` and `trailing_bytes`, the first byte after the member).
struct GzipError {
  GzipErrc code;
  std::uint64_t offset;
  friend bool operator==(const GzipError&, const GzipError&) = default;
};

/// What gunzip can fail with: the stream, or the caller's stop request.
using GunzipError = std::variant<GzipError, core::Cancelled>;

/// The decompressed bytes of exactly one gzip member that fills `compressed`:
/// a second member or any trailing byte is an error, not ignored. At most
/// `max_out` bytes are returned; one more is `too_large`.
///
/// Memory: the output never holds more than `max_out` + 1 bytes, however
/// much the input claims. Its capacity may be larger, by the string's growth
/// policy (at most twice the size in libstdc++, libc++ and MSVC's STL), so
/// the allocation is below 2 * (`max_out` + 1). An exact bound would need a
/// buffer the caller cannot take as a std::string without a full copy,
/// which costs the same peak.
///
/// Each step feeds zlib at most 1 MiB of input and takes at most 1 MiB of
/// output (from 64 KiB, growing with the output), and `stop` is polled
/// before each step. Allocation failure (also inside zlib) throws
/// std::bad_alloc; a zlib that refuses its own initialization throws
/// std::logic_error.
[[nodiscard]] std::expected<std::string, GunzipError> gunzip(
    std::span<const std::byte> compressed, std::uintmax_t max_out,
    const StopToken& stop = {});

/// The first `max_out` bytes that `compressed` inflates to, for a reader that
/// only sniffs what kind of file it has: `compressed` may be just the start of
/// a file. Fewer where the input ends or stops being gzip, none for what is
/// not gzip: what is wrong with a file is for its reader to say (gunzip).
/// Allocation failure throws as gunzip's does.
[[nodiscard]] std::string gunzip_start(std::span<const std::byte> compressed,
                                       std::size_t max_out);

/// Inflates one gzip member that arrives in pieces, for an input too large to
/// be in memory whole. The errors are gunzip's, with offsets into all of the
/// input so far; that the input ended before the member did is for the caller
/// to see (`ended`). Move-only; a moved-from one can only be destroyed.
class GunzipPieces {
 public:
  /// Allocation failure throws std::bad_alloc.
  GunzipPieces();
  GunzipPieces(const GunzipPieces&) = delete;
  GunzipPieces& operator=(const GunzipPieces&) = delete;
  GunzipPieces(GunzipPieces&&) noexcept;
  GunzipPieces& operator=(GunzipPieces&&) noexcept;
  ~GunzipPieces();

  struct Step {
    /// Bytes of the input that were used, and bytes of the output written.
    std::size_t taken;
    std::size_t made;
  };

  /// Inflates from the start of `in` into `out`, until one of them is used up
  /// or the member ends. With `out` full there may be more to come from what
  /// was taken already: go on, with an empty `in` if need be. Once the member
  /// has ended, any more input is `extra_member` (also a magic's first byte
  /// alone) or `trailing_bytes`. What inflates before the input is `corrupt`
  /// is given, and the error by the next step.
  [[nodiscard]] std::expected<Step, GzipError> step(
      std::span<const std::byte> in, std::span<char> out);

  /// The member is complete: its length and CRC are right.
  [[nodiscard]] bool ended() const noexcept;
  /// The bytes of input taken so far.
  [[nodiscard]] std::uint64_t offset() const noexcept;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

/// Deflates what is written to it into one gzip member, which goes to `out`
/// piece by piece: nothing is kept but zlib's window and one small buffer. The
/// member names no file and has no time in it.
class GzipSink {
 public:
  /// Takes the next bytes; false to stop (a stop request, a full disk).
  using Out = std::function<bool(std::string_view)>;

  /// Allocation failure throws std::bad_alloc.
  explicit GzipSink(Out out);
  GzipSink(const GzipSink&) = delete;
  GzipSink& operator=(const GzipSink&) = delete;
  GzipSink(GzipSink&&) = delete;
  GzipSink& operator=(GzipSink&&) = delete;
  ~GzipSink();

  /// Deflates `text`; false once `out` has said stop.
  [[nodiscard]] bool write(std::string_view text);
  /// Ends the member; nothing may be written after it. False as for write.
  [[nodiscard]] bool finish();

 private:
  struct State;
  std::unique_ptr<State> state_;
};

/// A gunzip failure as an io::Error, for a reader that inflates its input:
/// ParseError `too_large` past the cap, else `bad_gzip` with the compressed
/// offset as the column and the reason as the detail; a stop is Cancelled.
[[nodiscard]] Error gunzip_error(const GunzipError& e);

}  // namespace mov::io
