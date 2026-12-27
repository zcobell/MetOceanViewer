// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the live tests (label live, docs/providers-design.md §10.5) share:
// one GET through the real transport, retried once, and the rule that an
// unreachable origin skips the test case while a changed shape fails it.
// A body is read by io's readers, so "the shape" is what the app reads.

#include <QByteArray>
#include <optional>
#include <string_view>

#include "mov/fetch/error.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::providers::test::live {

/// An answered GET: the status, the body (decompressed when the server sent
/// Content-Encoding) and its Content-Type.
struct Reply {
  int status = 0;
  QByteArray body;
  QByteArray content_type;

  [[nodiscard]] std::string_view text() const& noexcept {
    return {body.constData(), static_cast<std::size_t>(body.size())};
  }
  [[nodiscard]] std::string_view text() const&& = delete;
  [[nodiscard]] std::string_view type() const& noexcept {
    return {content_type.constData(),
            static_cast<std::size_t>(content_type.size())};
  }
  [[nodiscard]] std::string_view type() const&& = delete;
};

/// The USGS key of the environment's MOV_USGS_API_KEY (the CLI's variable,
/// providers-design section 8), when it is set and valid; never printed.
/// The nightly job passes the optional secret USGS_API_KEY in it.
[[nodiscard]] std::optional<ApiKey> usgs_key();

/// GETs `target` through a QnamTransport with the providers' User-Agent
/// and `key` as X-Api-Key (USGS targets only: a key with any other origin
/// fails the test case). A transport failure that a later attempt may not
/// meet (DNS, connect, a dropped connection, a timeout), or a status the
/// fetch machine retries (429, 500, 502, 503, 504) is
/// retried once, 5 s later; if the retry fails the same way the test case
/// SKIPs (the origin is unreachable, not changed). Any other answer is
/// returned, and a refused redirect, a TLS failure or the body cap fails the
/// test case.
[[nodiscard]] Reply get(const io::wire::Target& target,
                        const std::optional<ApiKey>& key = std::nullopt);

/// SKIPs the test case when a provider's fetch failed because its origin
/// was unreachable (the failures get() retries, after the Network's own
/// retries; a gateway failure; the fetch's deadline); returns otherwise, so
/// the caller fails on every other failure.
void skip_if_unreachable(const fetch::Failure& failure);

}  // namespace mov::providers::test::live
