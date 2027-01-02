// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The redirect rule of QnamTransport (docs/providers-design.md §6.2), apart
// so it is table-tested.

#include <QUrl>

namespace mov::providers::detail {

/// Whether `target` is the origin of `request`: the same scheme, host and
/// port (case-insensitive scheme and host; a port left out is the scheme's
/// default, 443 for https and 80 for http). A redirect is followed only
/// then: every origin is https, so never to another server nor to http.
[[nodiscard]] bool same_origin(const QUrl& request, const QUrl& target);

}  // namespace mov::providers::detail
