// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The update check (docs/providers-design.md §6.8): GitHub's latest
// release, asked in the background with the ETag of the last answer.

#include <optional>
#include <variant>

#include "mov/core/version.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

/// A release to tell the user of (core::VersionNumber::is_update_for the
/// running version). Its notes are raw server text:
/// the UI shows them as plain text only (B23).
struct UpdateAvailable {
  io::wire::github::ReleaseInfo release;
  /// For the next check's If-None-Match; absent when the server sent none.
  std::optional<fetch::EntityTag> etag;
  friend bool operator==(const UpdateAvailable&,
                         const UpdateAvailable&) = default;
};

/// The latest release is no update for the running version.
struct NoNewerRelease {
  std::optional<fetch::EntityTag> etag;
  friend bool operator==(const NoNewerRelease&,
                         const NoNewerRelease&) = default;
};

/// The latest release is the one the stored ETag names (304): the app
/// keeps the outcome it stored with that ETag.
struct NotModified {
  friend constexpr bool operator==(NotModified, NotModified) = default;
};

/// No answer to act on: forbidden or rate-limited (403, 429), no release
/// (404), or the network failed. Not an error to show.
struct CheckSkipped {
  fetch::Failure why;
  friend bool operator==(const CheckSkipped&, const CheckSkipped&) = default;
};

using UpdateOutcome =
    std::variant<UpdateAvailable, NoNewerRelease, NotModified, CheckSkipped>;

/// What a check's result means for the running version.
[[nodiscard]] UpdateOutcome classify_update(
    const Result<fetch::github::Release>& result,
    const core::RunningVersion& running);

/// Asks GitHub for the project's latest release. The Network must outlive
/// it; `fetch` is a provider fetch: the Network's thread only, its Head
/// kept and cancelled as chain.hpp says.
class UpdateCheck {
 public:
  using Request = fetch::github::ReleaseRequest;
  using Value = fetch::github::Release;

  explicit UpdateCheck(Network& network) : network_{&network} {}

  /// One background exchange, not retried. `request.etag` goes out as
  /// If-None-Match; a 304 comes back as HttpError{304}, and
  /// classify_update turns it and every other failure into an outcome.
  /// The exchange has no timeout of its own: the caller bounds it and
  /// cancels the Head (app::ReleaseCheck: release_check_timeout).
  [[nodiscard]] Head<Result<Value>> fetch(Request request = {});

 private:
  Network* network_;
};

}  // namespace mov::providers
