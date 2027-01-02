// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/io/wire/origin_table.hpp"

/// What the app sends to the web services, as values
/// (docs/providers-design.md section 4.1): the requests it composes and the
/// links it follows, each to an origin of origin_table.hpp. Nothing here
/// encodes a URL; the Qt edge does that.
namespace mov::io::wire {

/// One query parameter, unencoded: the Qt edge percent-encodes it.
struct QueryParam {
  std::string name;
  std::string value;
  friend bool operator==(const QueryParam&, const QueryParam&) = default;
};

/// Why a text is not one segment of a path.
enum class SegmentError : std::uint8_t {
  /// Two slashes in a row, which a server may read as one.
  empty,
  /// "." or "..": they mean a place in the path, however they are written, and
  /// are taken out of a URL before it is sent.
  dots,
};

/// One name in a path, whatever it holds: a `/` in it is encoded, and so is a
/// `%`, so that "%2E" is those three characters and not a dot.
class PathSegment {
 public:
  [[nodiscard]] static std::expected<PathSegment, SegmentError> make(
      std::string text) {
    if (text.empty()) {
      return std::unexpected{SegmentError::empty};
    }
    if (text == "." or text == "..") {
      return std::unexpected{SegmentError::dots};
    }
    return PathSegment{std::move(text)};
  }

  /// Unencoded.
  [[nodiscard]] const std::string& text() const& noexcept { return text_; }
  const std::string& text() && = delete;

  friend bool operator==(const PathSegment&, const PathSegment&) = default;

 private:
  explicit PathSegment(std::string text) noexcept : text_{std::move(text)} {}

  std::string text_;
};

/// A request the app composes: an absolute path on `origin` and its
/// parameters, unencoded and in a fixed order, so a recorded exchange matches
/// byte for byte.
struct Composed {
  Origin origin;
  /// Each `/` in it parts two segments: for text of the app's own.
  std::string path;
  /// The segments after `path`. A station id that may hold a `/` goes here.
  std::vector<PathSegment> segments{};
  std::vector<QueryParam> query;
  friend bool operator==(const Composed&, const Composed&) = default;
};

/// Why a link the server handed out is not followed.
enum class LinkError : std::uint8_t {
  /// Longer than Verbatim::max_bytes.
  too_long,
  /// A byte outside RFC 3986's URI characters (white space, control and
  /// non-ASCII bytes, `\`, `"`, `<`, `>`, `{`, `}`, `|`, `^`, `` ` ``), a
  /// `#` (a fragment), `[` or `]` (IP literals, which no origin is), or a
  /// `%` not followed by two hexadecimal digits.
  bad_character,
  /// Not `base(origin)` followed by `/`: another scheme, host or port, or
  /// user information.
  other_origin,
  /// A path other than the pinned one (another collection).
  other_path,
};

/// A stable lower-case identifier, the enumerator's name (for an error's
/// subject and logs).
[[nodiscard]] constexpr std::string_view to_token(LinkError error) noexcept {
  switch (error) {
    case LinkError::too_long:
      return "too_long";
    case LinkError::bad_character:
      return "bad_character";
    case LinkError::other_origin:
      return "other_origin";
    case LinkError::other_path:
      break;
  }
  return "other_path";
}

/// A link the server handed out (a USGS page's `next`), sent as it is: the
/// Qt edge parses it in strict mode and encodes nothing. make() accepts only
/// the scheme, host and port of `base(origin)` (no port, no user
/// information) and exactly the path `pinned_path`, so a page can send the
/// client neither elsewhere nor to another collection
/// (docs/providers-design.md section 4.1, N B1). The query is the server's
/// and is kept byte for byte.
class Verbatim {
 public:
  /// The longest link followed (the USGS links are about 400 bytes).
  static constexpr std::size_t max_bytes = 8192;

  /// `pinned_path` is an absolute path ("/ogcapi/v1/collections/x/items").
  [[nodiscard]] static std::expected<Verbatim, LinkError> make(
      Origin origin, std::string_view pinned_path, std::string_view url);

  [[nodiscard]] Origin origin() const noexcept { return origin_; }
  /// The whole link, as received.
  [[nodiscard]] const std::string& url() const& noexcept { return url_; }
  const std::string& url() && = delete;

  friend bool operator==(const Verbatim&, const Verbatim&) = default;

 private:
  Verbatim(Origin origin, std::string url)
      : origin_{origin}, url_{std::move(url)} {}

  Origin origin_;
  std::string url_;
};

/// What one exchange asks for: a request the app composes, or a link the
/// server handed out.
using Target = std::variant<Composed, Verbatim>;

/// The origin a target goes to.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] inline Origin origin_of(const Target& target) noexcept {
  struct Of {
    Origin operator()(const Composed& c) const noexcept { return c.origin; }
    Origin operator()(const Verbatim& v) const noexcept { return v.origin(); }
  };
  return std::visit(Of{}, target);
}

}  // namespace mov::io::wire
