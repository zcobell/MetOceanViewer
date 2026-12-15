// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/required.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"

/// What the app's Query tab asks of the selected station, and make_request,
/// which turns it into a provider request or says why it cannot
/// (docs/gui-design.md sections 4.2 and 4.7). The query holds what the
/// request needs; units and the display time zone change only how a result
/// is shown, so they are the view's, not the query's.
namespace mov::core {

/// The latest `span` before now: the range ends at now floored to the
/// minute (the Query tab's presets).
struct Latest {
  WindowSpan span;
  friend constexpr bool operator==(Latest, Latest) = default;
};

/// A fixed range (the Query tab's Custom).
struct Between {
  TimeRange range;
  friend constexpr bool operator==(const Between&, const Between&) = default;
};

using QueryRange = std::variant<Latest, Between>;

/// A Latest range that does not fit a Time: now floored to the minute, or
/// that less the span, beyond +-max_abs_time_ms.
struct RangeOutOfBounds {
  friend constexpr bool operator==(RangeOutOfBounds,
                                   RangeOutOfBounds) = default;
};

/// The instants a query range covers at `now`. Between ignores `now`.
[[nodiscard]] constexpr std::expected<TimeRange, RangeOutOfBounds> range_at(
    const QueryRange& range, Time now) noexcept {
  using Out = std::expected<TimeRange, RangeOutOfBounds>;
  return std::visit(
      Overloaded{
          [now](const Latest& latest) -> Out {
            constexpr std::int64_t ms_per_minute = 60'000;
            const auto floored =
                detail::floor_to(now.time_since_epoch().count(), ms_per_minute);
            if (not floored) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            const auto end = detail::offset_time(Time{}, *floored);
            if (not end) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            // span >= 1 ms, so its negation cannot overflow.
            const auto begin =
                detail::offset_time(*end, -latest.span.duration().count());
            if (not begin) {
              return std::unexpected{RangeOutOfBounds{}};
            }
            return *TimeRange::make(*begin, *end);  // begin < end: span >= 1
          },
          [](const Between& between) -> Out { return between.range; }},
      range);
}

/// Why a query is not sent: its range does not fit, or the station does not
/// offer its product (CO-OPS) or series (USGS). Shown in the Query tab.
using QueryProblem =
    std::variant<RangeOutOfBounds, coops::NotOffered, usgs::NotOffered>;

/// A request of any provider: what make_request returns, whichever station
/// was selected.
using ProviderRequest =
    std::variant<coops::Request, usgs::Request, ndbc::StdMet>;

}  // namespace mov::core

namespace mov::core::coops {

/// A CO-OPS product without its datum: what the product menu picks.
using ProductChoice = std::variant<ObservedLevel, PredictedLevel,
                                   ObservedVsPredicted, Meteorological, AirGap>;

/// The product a choice is at a datum. The datum is used by water level
/// only: a met product and air gap have none.
[[nodiscard]] constexpr Product product_of(const ProductChoice& choice,
                                           Datum datum) noexcept {
  const auto level = [datum](LevelKind kind) -> Product {
    return WaterLevel{.kind = kind, .datum = datum};
  };
  return std::visit(Overloaded{[&](ObservedLevel o) { return level(o); },
                               [&](PredictedLevel p) { return level(p); },
                               [&](ObservedVsPredicted p) { return level(p); },
                               [](Meteorological m) -> Product { return m; },
                               [](AirGap a) -> Product { return a; }},
                    choice);
}

/// The Query tab's state for a CO-OPS station. The datum is a value of its
/// own: it is kept while a met product or air gap is chosen, so choosing
/// water level again brings it back.
struct Query {
  QueryRange range;
  ProductChoice product;
  Required<Datum> datum;
  friend constexpr bool operator==(const Query&, const Query&) = default;
};

}  // namespace mov::core::coops

namespace mov::core::usgs {

/// The Query tab's state for a USGS site: continuous values of a parameter
/// at a sublocation, or, before one is chosen, nullopt for the site's
/// default series (default_series). Daily values are not asked here: a
/// day range is the site's calendar days, which the core does not derive
/// from instants (decision 34).
struct Query {
  QueryRange range;
  std::optional<ByParameter> series;
  friend bool operator==(const Query&, const Query&) = default;
};

}  // namespace mov::core::usgs

namespace mov::core::ndbc {

/// The Query tab's state for an NDBC station: every standard-met column
/// comes in one request, so the column shown is the view's choice, not the
/// query's.
struct Query {
  QueryRange range;
  friend constexpr bool operator==(const Query&, const Query&) = default;
};

}  // namespace mov::core::ndbc

namespace mov::core {

/// The CO-OPS request of a query: RangeOutOfBounds, else
/// coops::NotOffered when the station does not offer the product at the
/// query's datum (offered()).
[[nodiscard]] constexpr std::expected<coops::Request, QueryProblem>
make_request(const StationId<provider::Coops>& station,
             const Capabilities<provider::Coops>& caps,
             const coops::Query& query, Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    // A new value, not range.error(): MSVC 19.44 reads copying an empty
    // class out of an expected as a read of an uninitialized symbol in a
    // constant expression.
    return std::unexpected{RangeOutOfBounds{}};
  }
  const coops::Product product = coops::product_of(query.product, query.datum);
  if (const auto offer = offered(caps, product); not offer) {
    return std::unexpected{offer.error()};
  }
  return coops::Request{
      .station = station, .range = *range, .product = product};
}

/// The USGS request of a query: continuous values of the query's series,
/// or of the site's default series (usgs::default_series) when it names
/// none. RangeOutOfBounds; else usgs::NotOffered: `parameter` when the
/// query names no series and the site has no default one, otherwise
/// offered()'s reason. `caps` holds the site's series as its metadata lists
/// them (UsgsProvider::series), not the station catalog's subset.
[[nodiscard]] std::expected<usgs::Request, QueryProblem> make_request(
    const StationId<provider::Usgs>& station,
    const Capabilities<provider::Usgs>& caps, const usgs::Query& query,
    Time now);

/// The NDBC request of a query: standard met over the query's range, or
/// RangeOutOfBounds. Every station is asked; one without the files fails at
/// the fetch. `caps` is taken so the three overloads have one shape.
[[nodiscard]] constexpr std::expected<ndbc::StdMet, QueryProblem> make_request(
    const StationId<provider::Ndbc>& station,
    const Capabilities<provider::Ndbc>& /*caps*/, const ndbc::Query& query,
    Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    // A new value, not range.error(): MSVC 19.44 reads copying an empty
    // class out of an expected as a read of an uninitialized symbol in a
    // constant expression.
    return std::unexpected{RangeOutOfBounds{}};
  }
  return ndbc::StdMet{.station = station, .range = *range};
}

}  // namespace mov::core
