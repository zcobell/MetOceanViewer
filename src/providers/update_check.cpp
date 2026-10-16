// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/update_check.hpp"

#include <QFuture>
#include <utility>

#include "job.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/plan.hpp"

namespace mov::providers {

UpdateOutcome classify_update(const Result<fetch::github::Release>& result,
                              core::VersionNumber current) {
  if (not result) {
    return CheckSkipped{.why = result.error()};
  }
  const auto& release = result->value;
  if (current < release.info.version) {
    return UpdateAvailable{.release = release.info, .etag = release.etag};
  }
  return NoNewerRelease{.etag = release.etag};
}

QFuture<Result<fetch::github::Release>> UpdateCheck::fetch(Request request) {
  using Plan = fetch::OneStage<fetch::github::ReleaseSpec>;
  return detail::start_job<Plan, Value>(
      *network_, std::move(request),
      FetchOptions{.priority = fetch::Priority::background,
                   .strictness = fetch::Strictness::strict,
                   .deadline = std::nullopt,
                   .retry = *fetch::RetryPolicy::make({.max_attempts = 1})},
      [](Result<Value> r) { return r; });
}

}  // namespace mov::providers
