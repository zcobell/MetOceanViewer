// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/providers/update_check.hpp"

#include <QFuture>
#include <utility>
#include <variant>

#include "mov/core/version.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/providers/detail/job.hpp"

namespace mov::providers {

UpdateOutcome classify_update(const Result<fetch::github::Release>& result,
                              const core::RunningVersion& running) {
  if (not result) {
    constexpr int not_modified = 304;
    const auto* http = std::get_if<fetch::HttpError>(&result.error().error);
    if (http != nullptr and http->status == not_modified) {
      return NotModified{};
    }
    return CheckSkipped{.why = result.error()};
  }
  const auto& release = result->value;
  if (release.info.version.is_update_for(running)) {
    return UpdateAvailable{.release = release.info, .etag = release.etag};
  }
  return NoNewerRelease{.etag = release.etag};
}

Head<Result<fetch::github::Release>> UpdateCheck::fetch(Request request) {
  using Plan = fetch::OneStage<fetch::github::ReleaseSpec>;
  return detail::start_job<Plan, Value>(
      *network_, std::move(request),
      FetchOptions{.priority = fetch::Priority::background,
                   .strictness = fetch::Strictness::strict,
                   .timeout = std::nullopt,
                   .retry = fetch::RetryPolicy::single_attempt()},
      [](Value&& v) { return std::move(v); });
}

}  // namespace mov::providers
