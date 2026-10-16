// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a provider stage adds to FetchSpec for the job that runs it
// (docs/providers-design.md §6.3, §6.11): the request each target puts on the
// wire, and the parse of an accepted body. Qt-free, so the provider specs are
// tested with recorded bodies and virtual time, without a transport.

#include <concepts>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mov/fetch/error.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::fetch {

/// What one exchange puts on the wire: the target, and the entity tag of a
/// conditional request (`If-None-Match`, the update check only).
struct WireRequest {
  io::wire::Target target;
  std::optional<std::string> if_none_match = std::nullopt;
  friend bool operator==(const WireRequest&, const WireRequest&) = default;
};

/// The body of an exchange the machine accepted (2xx), as the parse sees
/// it: the bytes (decompressed when the server sent Content-Encoding), the
/// Content-Type and the ETag (empty when absent).
struct Body {
  std::string_view text;
  std::string_view content_type{};
  std::string_view etag{};

  [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
    return std::as_bytes(std::span{text.data(), text.size()});
  }
};

/// What a parse gives the machine: the slot's page, or Absent, with the
/// parse's warnings.
template <class Parsed>
using ParseResult = std::expected<io::Read<SlotResult<Parsed>>, Error>;

/// A stage the job can run: a FetchSpec whose targets say what they send,
/// and whose bodies it can parse. Both are functions of the target alone
/// (a second stage's request lives inside the Then machine, out of the
/// job's reach), so a target carries what its parse needs (USGS: the
/// epoch; NDBC: the extent to clip to).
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
  return Error{std::move(e)};
}

}  // namespace mov::fetch
