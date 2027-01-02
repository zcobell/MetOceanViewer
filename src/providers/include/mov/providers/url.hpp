// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QUrl>

#include "mov/fetch/spec/wire.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::providers {

/// The URL of a target (docs/providers-design.md §4.1): a composed request
/// is `base(origin)` + path + segments + the parameters in their order,
/// percent-encoded except RFC 3986's unreserved characters and, but for the
/// segments, `,`, `:` and `/` (USGS lists and intervals stay readable); a
/// space is %20, never `+`; a verbatim link is
/// the server's own text, parsed strictly and not re-encoded. The same
/// target always gives the same URL, so a recorded exchange matches it.
[[nodiscard]] QUrl to_qurl(const io::wire::Target& target);

/// A form as the body of a POST (application/x-www-form-urlencoded): each byte
/// of a name or value but RFC 3986's unreserved characters percent-encoded, a
/// space as %20.
[[nodiscard]] QByteArray to_form_body(const fetch::Form& form);

}  // namespace mov::providers
