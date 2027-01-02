// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/io/wire/origin.hpp"

/// What a response body says before any parser reads its data
/// (docs/providers-design.md sections 4.2 and 4.3): data, no data, or a
/// refusal by the service. What a caller does with each is its own policy.
namespace mov::io::wire {

/// Why a service refused a request whose HTTP exchange succeeded.
enum class ServiceErrc : std::uint8_t {
  /// CO-OPS "The station is not a valid station or there is system error.":
  /// a bad id, or a passing outage of the service.
  station_or_system,
  /// The station does not serve the datum, or the request named none.
  datum_unavailable,
  /// The window is longer than the service serves: a planner bug.
  range_exceeded,
  /// A parameter the service refused (a date, a product, a list type).
  invalid_parameter,
  /// The service's gateway failed in front of it ("Network error
  /// communicating with endpoint"), a transient failure.
  gateway,
  api_key_invalid,
  /// Too many requests, said in the body of a 200
  /// (OriginRow::limits_in_body). ServiceError::rate_limited makes it.
  rate_limited,
  /// A body that is not what the endpoint serves: markup where JSON or text
  /// was expected (a maintenance or captive-portal page).
  unexpected_content,
  unknown,
};

/// Whether a refusal is the service's own answer to the request, stating why
/// it refused (a CO-OPS 400 may carry only these; decision 40), rather than
/// a gateway's failure in front of it, unexpected content or a key the
/// service did not take.
[[nodiscard]] constexpr bool is_service_refusal(ServiceErrc code) noexcept {
  switch (code) {
    case ServiceErrc::station_or_system:
    case ServiceErrc::datum_unavailable:
    case ServiceErrc::range_exceeded:
    case ServiceErrc::invalid_parameter:
    case ServiceErrc::unknown:
      return true;
    case ServiceErrc::gateway:
    case ServiceErrc::api_key_invalid:
    case ServiceErrc::rate_limited:
    case ServiceErrc::unexpected_content:
      break;
  }
  return false;
}

/// A refusal and the service's own words: the message (trimmed of surrounding
/// white space), or the Content-Type of unexpected content, at most
/// `max_text_bytes` and cut on a UTF-8 boundary. The text is raw server
/// bytes, which whatever shows it must escape.
class ServiceError {
 public:
  static constexpr std::size_t max_text_bytes = 120;

  [[nodiscard]] static ServiceError make(Origin origin, ServiceErrc code,
                                         std::string_view text);
  /// A rate_limited, with how long the service asks its client to wait, where
  /// it says so.
  [[nodiscard]] static ServiceError rate_limited(
      Origin origin, std::string_view text,
      std::optional<std::chrono::seconds> retry_after);

  [[nodiscard]] Origin origin() const noexcept { return origin_; }
  [[nodiscard]] ServiceErrc code() const noexcept { return code_; }
  [[nodiscard]] const std::string& text() const& noexcept { return text_; }
  const std::string& text() && = delete;
  /// Of a rate_limited alone.
  [[nodiscard]] std::optional<std::chrono::seconds> retry_after()
      const noexcept {
    return retry_after_;
  }

  friend bool operator==(const ServiceError&, const ServiceError&) = default;

 private:
  ServiceError(Origin origin, ServiceErrc code, std::string text)
      : origin_{origin}, code_{code}, text_{std::move(text)} {}

  Origin origin_;
  ServiceErrc code_;
  std::string text_;
  std::optional<std::chrono::seconds> retry_after_;
};

/// The service says it has no data for the request: not a refusal.
struct NoData {
  friend constexpr bool operator==(NoData, NoData) = default;
};

/// The body is the service's data (or what claims to be): the parser for the
/// request decides whether it is well formed.
struct Payload {
  friend constexpr bool operator==(Payload, Payload) = default;
};

using BodyClass = std::variant<Payload, NoData, ServiceError>;

}  // namespace mov::io::wire
