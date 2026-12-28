// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a fetch does with an exchange's outcome, and how hard it may press a
// host (docs/providers-design.md §5.3). The retry timing is retry.hpp's,
// the per-exchange limits limits.hpp's.

#include <array>
#include <chrono>
#include <cstdint>

#include "mov/fetch/origin.hpp"
#include "mov/io/wire/service.hpp"

namespace mov::fetch {

/// How an exchange failed below HTTP. The Qt transport maps its network
/// errors onto these; nothing in fetch sees Qt.
enum class TransportErrc : std::uint8_t {
  inactivity_timeout,  ///< no byte for too long (§5.3, exchange limits)
  too_slow,            ///< under the throughput floor
  connection_refused,
  connection_closed,  ///< closed before the response was complete
  host_not_found,
  tls,
  redirect_refused,  ///< to another origin, to http, or past the limit
  body_too_large,
  other,
};

/// What the fetch machine does with one exchange's outcome.
enum class Verdict : std::uint8_t {
  accept,
  /// CO-OPS's 400 (decision 40): the body is parsed for the service's
  /// refusal, which then decides as a refusal in a 200 would; a body that
  /// states none fails the unit HttpError with the status.
  refusal,
  retry,
  absent,     ///< NDBC's 404: the file does not exist, try the next one
  cool_down,  ///< 429: the origin waits, then the exchange is retried
  fail,
};

/// A failure the next attempt may not meet again (a timeout, a refused or
/// dropped connection) is retried; one it would meet again (DNS, TLS, a
/// refused redirect, the body cap) fails at once.
[[nodiscard]] constexpr Verdict classify(TransportErrc code) noexcept {
  switch (code) {
    case TransportErrc::inactivity_timeout:
    case TransportErrc::too_slow:
    case TransportErrc::connection_refused:
    case TransportErrc::connection_closed:
      return Verdict::retry;
    case TransportErrc::host_not_found:
    case TransportErrc::tls:
    case TransportErrc::redirect_refused:
    case TransportErrc::body_too_large:
    case TransportErrc::other:
      break;
  }
  return Verdict::fail;
}

/// Whether an HTTP status is 2xx: the exchange succeeded.
[[nodiscard]] constexpr bool is_success(int status) noexcept {
  constexpr int ok_first = 200;
  constexpr int ok_last = 299;
  return status >= ok_first and status <= ok_last;
}

/// An HTTP status: 2xx is accepted; CO-OPS's 400 (both APIs) is read for
/// its refusal (decision 40); 429 cools the origin down and retries; 500,
/// 502, 503 and 504 are retried; NDBC's 404 means the file does not exist
/// (the next spelling or source is tried); everything else, a status
/// outside 100..599 included, fails without its body being read. Redirects
/// are the transport's, so a 3xx that arrives here fails too.
[[nodiscard]] constexpr Verdict classify(Origin origin, int status) noexcept {
  constexpr int bad_request = 400;
  constexpr int not_found = 404;
  constexpr int too_many_requests = 429;
  constexpr int internal_error = 500;
  constexpr int bad_gateway = 502;
  constexpr int unavailable = 503;
  constexpr int gateway_timeout = 504;
  if (is_success(status)) {
    return Verdict::accept;
  }
  if (status == too_many_requests) {
    return Verdict::cool_down;
  }
  if (status == internal_error or status == bad_gateway or
      status == unavailable or status == gateway_timeout) {
    return Verdict::retry;
  }
  if (status == not_found and origin == Origin::ndbc) {
    return Verdict::absent;
  }
  if (status == bad_request and
      (origin == Origin::coops_data or origin == Origin::coops_metadata)) {
    return Verdict::refusal;
  }
  return Verdict::fail;
}

/// Whether the machine reads the body of an answer with this verdict (a 2xx,
/// or a CO-OPS 400 read for its refusal): the transport refuses such a body
/// past the cap as body_too_large, and hands every other status on as a
/// response, whatever its body.
[[nodiscard]] constexpr bool reads_body(Verdict verdict) noexcept {
  return verdict == Verdict::accept or verdict == Verdict::refusal;
}

/// A service's refusal in a body the exchange accepted: an API gateway's
/// failure is transient, retried with backoff as a 5xx is; station_or_system
/// (a bad id or a passing outage) is retried, once (the machine counts);
/// every other refusal fails at once, api_key_invalid included (never a
/// silent retry without the key).
[[nodiscard]] constexpr Verdict classify(io::wire::ServiceErrc code) noexcept {
  using io::wire::ServiceErrc;
  switch (code) {
    case ServiceErrc::station_or_system:
    case ServiceErrc::gateway:
      return Verdict::retry;
    case ServiceErrc::datum_unavailable:
    case ServiceErrc::range_exceeded:
    case ServiceErrc::invalid_parameter:
    case ServiceErrc::api_key_invalid:
    case ServiceErrc::unexpected_content:
    case ServiceErrc::unknown:
      break;
  }
  return Verdict::fail;
}

/// Whether the USGS API key is attached: a keyed client may press harder.
enum class KeyPresence : std::uint8_t { none, present };

/// Who goes first where a host's exchanges wait (OriginGate), the most urgent
/// first.
enum class Priority : std::uint8_t {
  interactive,  ///< what the user looks at: the selected station
  secondary,    ///< shown beside it: the compared stations
  background,   ///< nobody waits for it: a catalog refresh, the update check
};

/// Every priority, in enumerator order.
inline constexpr std::array<Priority, 3> every_priority{
    Priority::interactive, Priority::secondary, Priority::background};

/// A server the origins live on: admission is per host (OriginGate), so
/// the two CO-OPS origins, which share api.tidesandcurrents.noaa.gov, share
/// its places, spacing and cool-downs. Origins stay distinct everywhere
/// else (classify, the wire spellings).
enum class Host : std::uint8_t { coops, usgs, ndbc, github };

/// Every host, in enumerator order.
inline constexpr std::array<Host, 4> every_host{Host::coops, Host::usgs,
                                                Host::ndbc, Host::github};

[[nodiscard]] constexpr Host host_of(Origin origin) noexcept {
  switch (origin) {
    case Origin::coops_data:
    case Origin::coops_metadata:
      return Host::coops;
    case Origin::usgs:
      return Host::usgs;
    case Origin::ndbc:
      return Host::ndbc;
    case Origin::github:
      break;
  }
  return Host::github;
}

/// How hard one host is pressed, across every job and its origins: at most
/// `max_in_flight` exchanges at once, starts at least `min_spacing` apart.
struct HostPolicy {
  std::uint8_t max_in_flight;
  std::chrono::milliseconds min_spacing;
  friend constexpr bool operator==(HostPolicy, HostPolicy) = default;
};

/// The per-host limits. CO-OPS publishes no number (throttling exists), and
/// its data and metadata APIs are one server; USGS allows a keyed client
/// more requests; NDBC is a file server, one at a time; the update check
/// makes one request.
[[nodiscard]] constexpr HostPolicy policy(Host host, KeyPresence key) noexcept {
  using std::chrono::milliseconds;
  constexpr std::uint8_t keyed_usgs = 4;
  switch (host) {
    case Host::coops:
      return {.max_in_flight = 2, .min_spacing = milliseconds{200}};
    case Host::usgs:
      return {.max_in_flight =
                  key == KeyPresence::present ? keyed_usgs : std::uint8_t{2},
              .min_spacing = milliseconds{0}};
    case Host::ndbc:
      return {.max_in_flight = 1, .min_spacing = milliseconds{250}};
    case Host::github:
      break;
  }
  return {.max_in_flight = 1, .min_spacing = milliseconds{0}};
}

}  // namespace mov::fetch
