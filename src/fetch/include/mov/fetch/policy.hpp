// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What a fetch does with an exchange's outcome, and how hard it may press a
// host (docs/providers-design.md §5.3). The retry timing is retry.hpp's,
// the per-exchange limits limits.hpp's.

#include <algorithm>
#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>

#include "mov/fetch/origin.hpp"
#include "mov/io/wire/origin_table.hpp"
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
  /// A 400 whose body may say why: it is parsed for the service's refusal,
  /// which then decides as a refusal in a 200 would; a body that states none
  /// fails the unit HttpError with the status.
  refusal,
  /// A 404 whose body says what it means: as refusal, but a body that says
  /// there is no data makes the exchange Absent.
  absent_or_refusal,
  retry,
  absent,     ///< a 404 that says it all: there is none, try the next one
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

/// An HTTP status of the origin in `row`: 2xx is accepted; 429 cools the
/// origin down and retries; 500, 502, 503 and 504 are retried; a 400 or 404 is
/// what the row says; everything else, a status outside 100..599 included,
/// fails without its body being read. Redirects are the transport's, so a 3xx
/// that arrives here fails too.
[[nodiscard]] constexpr Verdict classify(const io::wire::OriginRow& row,
                                         int status) noexcept {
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
  if (status == not_found) {
    switch (row.not_found) {
      case io::wire::NotFound::absent:
        return Verdict::absent;
      case io::wire::NotFound::read_body:
        return Verdict::absent_or_refusal;
      case io::wire::NotFound::fail:
        break;
    }
  }
  if (status == bad_request and
      row.bad_request == io::wire::BadRequest::read_body) {
    return Verdict::refusal;
  }
  return Verdict::fail;
}
[[nodiscard]] constexpr Verdict classify(Origin origin, int status) noexcept {
  return classify(io::wire::row_of(origin), status);
}

/// Whether the machine reads the body of an answer with this verdict (a 2xx,
/// or a 400 or 404 whose body the origin's row says to read): the transport
/// refuses such a body past the cap as body_too_large, and hands every other
/// status on as a response, whatever its body.
[[nodiscard]] constexpr bool reads_body(Verdict verdict) noexcept {
  return verdict == Verdict::accept or verdict == Verdict::refusal or
         verdict == Verdict::absent_or_refusal;
}

/// A service's refusal in a body the exchange accepted: an API gateway's
/// failure is transient, retried with backoff as a 5xx is; station_or_system
/// (a bad id or a passing outage) is retried, once (the machine counts);
/// rate_limited is a 429 (`refused`, spec/wire.hpp, makes it one); every other
/// refusal fails at once, api_key_invalid included (never a silent retry
/// without the key).
[[nodiscard]] constexpr Verdict classify(io::wire::ServiceErrc code) noexcept {
  using io::wire::ServiceErrc;
  switch (code) {
    case ServiceErrc::station_or_system:
    case ServiceErrc::gateway:
      return Verdict::retry;
    case ServiceErrc::rate_limited:
      return Verdict::cool_down;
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

/// A server the origins live on, by the name in their rows: admission is per
/// host (OriginGate), so the two CO-OPS origins, which share
/// api.tidesandcurrents.noaa.gov, share its places, spacing and cool-downs.
/// Origins stay distinct everywhere else (classify, the wire spellings). Only
/// host_of makes one.
class Host {
 public:
  /// Its place in every_host, for an array of one value per host.
  [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }
  /// Its first origin's row, whose limits every origin on it has.
  [[nodiscard]] constexpr const io::wire::OriginRow& row() const noexcept;
  /// In the order of every_host.
  friend constexpr auto operator<=>(Host, Host) = default;

 private:
  friend constexpr Host host_of(Origin origin) noexcept;

  explicit constexpr Host(std::uint8_t index) noexcept : index_{index} {}

  std::uint8_t index_;
};

namespace detail {

/// The first origin on `origin`'s host, by the names in the rows.
[[nodiscard]] constexpr Origin first_on_host(Origin origin) noexcept {
  return std::ranges::find(io::wire::origin_table,
                           io::wire::host_name(io::wire::row_of(origin)),
                           io::wire::host_name)
      ->origin;
}

/// The origins that are the first on their host, in order: one per host.
inline constexpr auto first_origins = [] {
  constexpr auto is_first = [](Origin origin) {
    return first_on_host(origin) == origin;
  };
  constexpr auto count =
      static_cast<std::size_t>(std::ranges::count_if(every_origin, is_first));
  std::array<Origin, count> out{};
  std::ranges::copy_if(every_origin, out.begin(), is_first);
  return out;
}();

/// Each origin's host, as its place in first_origins: looked up at every
/// call of the gate, where no names are compared.
inline constexpr auto host_indices = [] {
  std::array<std::uint8_t, every_origin.size()> out{};
  std::ranges::transform(every_origin, out.begin(), [](Origin origin) {
    return static_cast<std::uint8_t>(
        std::ranges::find(first_origins, first_on_host(origin)) -
        first_origins.begin());
  });
  return out;
}();

}  // namespace detail

constexpr const io::wire::OriginRow& Host::row() const noexcept {
  return io::wire::row_of(detail::first_origins[index_]);
}

[[nodiscard]] constexpr Host host_of(Origin origin) noexcept {
  return Host{detail::host_indices[static_cast<std::size_t>(
      std::to_underlying(origin))]};
}

/// Every host, in the order of its first origin.
inline constexpr auto every_host =
    std::apply([](auto... origin) { return std::array{host_of(origin)...}; },
               detail::first_origins);

/// How hard one host is pressed, across every job and its origins: at most
/// `max_in_flight` exchanges at once, starts at least `min_spacing` apart.
struct HostPolicy {
  std::uint8_t max_in_flight;
  std::chrono::milliseconds min_spacing;
  friend constexpr bool operator==(HostPolicy, HostPolicy) = default;
};

/// The host's limits, from its origins' rows.
[[nodiscard]] constexpr HostPolicy policy(Host host, KeyPresence key) noexcept {
  const io::wire::OriginRow& row = host.row();
  return {
      .max_in_flight = key == KeyPresence::present
                           ? row.in_flight_with_usgs_key.value_or(row.in_flight)
                           : row.in_flight,
      .min_spacing = row.spacing};
}

}  // namespace mov::fetch
