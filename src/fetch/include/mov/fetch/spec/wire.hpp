// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a provider stage adds to FetchSpec for the job that runs it
// (docs/providers-design.md §6.3, §6.11): the request each target puts on the
// wire, and the parse of an accepted body. Qt-free, so the provider specs are
// tested with recorded bodies and virtual time, without a transport.

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::fetch {

/// An HTTP entity tag as the server wrote it (`W/"abc"`, quotes included):
/// 1 to max_bytes visible ASCII bytes, so it goes back in If-None-Match
/// unchanged and an empty header is never a tag.
class EntityTag {
 public:
  static constexpr std::size_t max_bytes = 1024;

  [[nodiscard]] static std::optional<EntityTag> make(std::string_view text) {
    constexpr char first_visible = '!';
    constexpr char last_visible = '~';
    if (text.empty() or text.size() > max_bytes or
        not std::ranges::all_of(text, [](char c) {
          return c >= first_visible and c <= last_visible;
        })) {
      return std::nullopt;
    }
    return EntityTag{std::string{text}};
  }

  [[nodiscard]] std::string_view view() const& noexcept { return text_; }
  [[nodiscard]] std::string_view view() const&& = delete;

  friend bool operator==(const EntityTag&, const EntityTag&) = default;

 private:
  explicit EntityTag(std::string text) : text_{std::move(text)} {}

  std::string text_;
};

/// One field of a form: plain text, encoded where it is sent.
struct FormField {
  std::string name;
  std::string value;
  friend bool operator==(const FormField&, const FormField&) = default;
};
using Form = std::vector<FormField>;

struct Get {
  /// Of a conditional request (`If-None-Match`): the update check only.
  std::optional<EntityTag> if_none_match = std::nullopt;
  friend bool operator==(const Get&, const Get&) = default;
};
/// Of a service that is asked by POST. Such a request reads, as a GET does: it
/// may be sent again, and its answer may be kept.
struct Post {
  Form form;
  friend bool operator==(const Post&, const Post&) = default;
};

/// What one exchange puts on the wire.
struct WireRequest {
  io::wire::Target target;
  std::variant<Get, Post> method = Get{};
  friend bool operator==(const WireRequest&, const WireRequest&) = default;
};

/// The body of an exchange the machine gave to the parse, as the parse sees
/// it: the bytes (decompressed when the server sent Content-Encoding), the
/// Content-Type, the ETag and the HTTP status: 2xx, or a 400 or 404 whose body
/// the origin's row says to read (CO-OPS's 400), which a parse reads only for
/// the refusal, or at a 404 for "no data" (Absent), never as data.
struct Body {
  static constexpr int ok = 200;

  std::string_view text;
  std::string_view content_type{};
  std::optional<EntityTag> etag{};
  int status = ok;

  /// Whether the status is 2xx: the body is the service's answer, data or
  /// a refusal in a 200.
  [[nodiscard]] bool success() const noexcept { return is_success(status); }

  [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
    return std::as_bytes(std::span{text.data(), text.size()});
  }
};

/// What a parse gives the machine: the slot's page, or Absent, with the
/// parse's warnings. A service that says "too many requests" in its answer and
/// not in the status is a ServiceError::rate_limited, which `refused` makes the
/// RateLimited of a 429: the machine then holds the host and asks again.
template <class Parsed>
using ParseResult = std::expected<io::Read<SlotResult<Parsed>>, Error>;

/// A stage the job can run: a FetchSpec whose targets say what they send,
/// and whose bodies it can parse. Both are functions of the target alone
/// (a second stage's request lives inside the Then machine, out of the
/// job's reach), so a target carries what its parse needs (USGS: the
/// epoch; NDBC: the extent to clip to). The target's origin is the one its
/// wire request goes to (tested per spec): the Network attaches the USGS key
/// by the wire target's origin.
template <class S>
concept WireSpec =
    FetchSpec<S> and requires(const typename S::Target& target, Body body,
                              const io::ReadContext& ctx) {
      { S::wire(target) } -> std::same_as<WireRequest>;
      {
        S::parse(target, body, ctx)
      } -> std::same_as<ParseResult<typename S::Parsed>>;
    };

/// A service's refusal as the parse's error.
[[nodiscard]] inline Error refused(io::wire::ServiceError e) {
  if (e.code() == ServiceErrc::rate_limited) {
    return Error{
        RateLimited{.origin = e.origin(), .retry_after = e.retry_after()}};
  }
  return Error{std::move(e)};
}

}  // namespace mov::fetch
