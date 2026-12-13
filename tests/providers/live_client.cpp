// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "live_client.hpp"

#include <QObject>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/describe.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/url.hpp"
#include "mov/providers/user_agent.hpp"
#include "mov/test/env.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::providers::test::live {

namespace {

using namespace std::chrono_literals;

// Longer than the transport's own inactivity timeout (30 s): a stalled
// exchange ends as inactivity_timeout before this.
constexpr std::chrono::milliseconds exchange_timeout = 90s;
constexpr std::chrono::milliseconds retry_delay = 5s;
constexpr int github_rate_limited = 403;

// A failure the next attempt may not meet: the origin is unreachable for
// now. DNS counts (section 10.5: "DNS, connect, 5xx after the retry" skip),
// unlike fetch::classify(TransportErrc), which fails it at once: a live
// skip is reported in the job's summary (live-api.yml), so a hostname that
// stays gone is seen. A TLS failure, a refused redirect or the body cap
// would be met again: those are changes, and fail.
[[nodiscard]] constexpr bool transient(fetch::TransportErrc code) noexcept {
  switch (code) {
    case fetch::TransportErrc::inactivity_timeout:
    case fetch::TransportErrc::too_slow:
    case fetch::TransportErrc::connection_refused:
    case fetch::TransportErrc::connection_closed:
    case fetch::TransportErrc::host_not_found:
    case fetch::TransportErrc::other:
      return true;
    case fetch::TransportErrc::tls:
    case fetch::TransportErrc::redirect_refused:
    case fetch::TransportErrc::body_too_large:
      break;
  }
  return false;
}

// The statuses the fetch machine retries or cools down for (fetch's one
// table): 429 and 500, 502, 503, 504.
[[nodiscard]] constexpr bool transient(fetch::Origin origin,
                                       int status) noexcept {
  const fetch::Verdict v = fetch::classify(origin, status);
  return v == fetch::Verdict::retry or v == fetch::Verdict::cool_down;
}

// One exchange, driven to its completion; nullopt when it did not complete
// in time (then aborted).
[[nodiscard]] std::optional<Completion> exchange(
    QnamTransport& transport, const io::wire::Target& target,
    const std::optional<ApiKey>& key) {
  QObject receiver;
  std::optional<Completion> done;
  Exchange running = transport.start(
      HttpRequest{.url = to_qurl(target),
                  .origin = io::wire::origin_of(target),
                  .user_agent = default_user_agent().toUtf8(),
                  .api_key = key},
      &receiver, [&done](Completion c) { done = std::move(c); });
  const bool finished = mov::test::drive_until(
      [&done] { return done.has_value(); }, exchange_timeout);
  running.abort();
  mov::test::flush_deferred_deletes();
  return finished ? std::move(done) : std::nullopt;
}

// Why an attempt is worth one retry, or nullopt when it is not.
[[nodiscard]] std::optional<std::string> transient_failure(
    const std::optional<Completion>& c, fetch::Origin origin) {
  if (not c) {
    return "no completion within the test's timeout";
  }
  return std::visit(
      core::Overloaded{
          [origin](const Answered& a) -> std::optional<std::string> {
            if (transient(origin, a.response.status)) {
              return "HTTP " + std::to_string(a.response.status);
            }
            return std::nullopt;
          },
          [origin](fetch::TransportErrc e) -> std::optional<std::string> {
            if (transient(e)) {
              return describe(fetch::Error{
                  fetch::TransportError{.code = e, .origin = origin}});
            }
            return std::nullopt;
          }},
      *c);
}

}  // namespace

std::optional<ApiKey> usgs_key() {
  const auto text = mov::test::env("MOV_USGS_API_KEY");
  if (not text or text->empty()) {
    return std::nullopt;
  }
  auto key = ApiKey::make(*text);
  if (not key) {
    WARN("MOV_USGS_API_KEY is set but is not a key: requests go keyless");
    return std::nullopt;
  }
  return *std::move(key);
}

Reply get(const io::wire::Target& target, const std::optional<ApiKey>& key) {
  const std::string url = to_qurl(target).toString().toStdString();
  const fetch::Origin origin = io::wire::origin_of(target);
  // The key goes to the USGS origin only, as the Network attaches it.
  REQUIRE((not key or origin == fetch::Origin::usgs));
  QnamTransport transport;
  auto c = exchange(transport, target, key);
  if (const auto why = transient_failure(c, origin)) {
    WARN("retrying once, " << *why << ": " << url);
    [[maybe_unused]] const bool waited =
        mov::test::drive_until([] { return false; }, retry_delay);
    c = exchange(transport, target, key);
    if (const auto again = transient_failure(c, origin)) {
      SKIP("origin unreachable (" << *again << "): " << url);
    }
  }
  if (not c) {
    FAIL("no completion: " << url);  // transient_failure saw it; unreachable
    return {};
  }
  if (const auto* e = std::get_if<fetch::TransportErrc>(&*c)) {
    FAIL("a failure a retry would meet again ("
         << describe(fetch::Error{
                fetch::TransportError{.code = *e, .origin = origin}})
         << "): " << url);
  }
  auto& answered = std::get<Answered>(*c);
  return Reply{.status = answered.response.status,
               .body = std::move(answered.body),
               .content_type = std::move(answered.content_type)};
}

// The skip/fail contract, pinned.
static_assert(transient(fetch::TransportErrc::host_not_found) and
              transient(fetch::TransportErrc::inactivity_timeout) and
              not transient(fetch::TransportErrc::tls) and
              not transient(fetch::TransportErrc::redirect_refused) and
              not transient(fetch::TransportErrc::body_too_large));
static_assert(transient(fetch::Origin::usgs, 503) and
              transient(fetch::Origin::usgs, 429) and
              not transient(fetch::Origin::usgs, 501) and
              not transient(fetch::Origin::coops_data, 400));

void skip_if_unreachable(const fetch::Failure& failure) {
  const bool unreachable = std::visit(
      core::Overloaded{
          [](const fetch::TransportError& e) { return transient(e.code); },
          [](const fetch::HttpError& e) {
            // GitHub's keyless limit (60 an hour, shared by a CI runner's
            // address) answers 403.
            return transient(e.origin, e.status) or
                   (e.origin == fetch::Origin::github and
                    e.status == github_rate_limited);
          },
          [](const fetch::RateLimited&) { return true; },
          [](const fetch::DeadlineExceeded&) { return true; },
          [](const fetch::ServiceError& e) {
            return e.code() == fetch::ServiceErrc::gateway;
          },
          [](const auto&) { return false; }},
      failure.error);
  if (unreachable) {
    SKIP("origin unreachable: " << describe(failure));
  }
}

}  // namespace mov::providers::test::live
