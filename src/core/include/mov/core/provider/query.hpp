// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <concepts>
#include <cstdint>
#include <expected>
#include <type_traits>
#include <utility>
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

/// What the app's query (the Details bar) asks of the selected station, and
/// make_request, which turns it into a provider request or says why it cannot
/// (docs/gui-design.md sections 4.2 and 4.7). The query holds what the
/// request needs; units and the display time zone change only how a result
/// is shown, so they are the view's, not the query's.
namespace mov::core {

/// The latest `span` before now: the range ends at now floored to the
/// minute (the Range field's presets).
struct Latest {
  WindowSpan span;
  friend constexpr bool operator==(Latest, Latest) = default;
};

/// A fixed range (the Range field's Custom).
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
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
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

/// Instants that a query range was not.
struct OtherInstants {
  friend constexpr bool operator==(OtherInstants, OtherInstants) = default;
};

/// A query range with the instants that it was when it was asked: a Between is
/// its own, and a Latest was as long as its span. When that was is not checked.
class ResolvedRange {
 public:
  // std::visit throws only on a valueless variant.
  // NOLINTNEXTLINE(bugprone-exception-escape)
  [[nodiscard]] static constexpr std::expected<ResolvedRange, OtherInstants>
  make(const QueryRange& range, const TimeRange& at) noexcept {
    const bool agree = std::visit(
        Overloaded{
            [&at](const Latest& latest) {
              // A span is positive, and unsigned nothing overflows.
              return detail::positive_distance(
                         at.begin().time_since_epoch().count(),
                         at.end().time_since_epoch().count()) ==
                     static_cast<std::uint64_t>(latest.span.duration().count());
            },
            [&at](const Between& between) { return between.range == at; }},
        range);
    if (not agree) {
      return std::unexpected{OtherInstants{}};
    }
    return ResolvedRange{range, at};
  }

  [[nodiscard]] constexpr const QueryRange& range() const& noexcept {
    return range_;
  }
  [[nodiscard]] constexpr const TimeRange& at() const& noexcept { return at_; }

  friend constexpr bool operator==(const ResolvedRange&,
                                   const ResolvedRange&) = default;

 private:
  constexpr ResolvedRange(const QueryRange& range, const TimeRange& at) noexcept
      : range_{range}, at_{at} {}

  QueryRange range_;
  TimeRange at_;
};

/// Why a query is not sent, whatever the provider: its range does not fit,
/// or the station does not offer its product (CO-OPS) or series (USGS).
/// The Details panel's message says it. Each make_request returns a narrower
/// error; to_query_problem widens it.
using QueryProblem =
    std::variant<RangeOutOfBounds, coops::NotOffered, usgs::NotOffered>;

/// An error of one make_request as a QueryProblem.
[[nodiscard]] constexpr QueryProblem to_query_problem(
    RangeOutOfBounds /*problem*/) noexcept {
  return RangeOutOfBounds{};
}
template <class... A>
  requires(std::constructible_from<QueryProblem, A> and ...)
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr QueryProblem to_query_problem(
    const std::variant<A...>& problem) noexcept {
  // RangeOutOfBounds is made anew, not copied: see make_request.
  return std::visit(Overloaded{[](const RangeOutOfBounds&) -> QueryProblem {
                                 return RangeOutOfBounds{};
                               },
                               [](const auto& p) -> QueryProblem { return p; }},
                    problem);
}

/// A request of any provider: one alternative per data provider, in the
/// order of providers::DataProviders and io::CatalogProviders, which a
/// static_assert in mov/providers/data_providers.hpp checks (core cannot see
/// those lists). A new network is an alternative here and an entry in both
/// (docs/adding-a-network.md).
using ProviderRequest =
    std::variant<coops::Request, usgs::Request, ndbc::StdMet>;

}  // namespace mov::core

/// The queries. A query says what is wanted, a request what is sent: a query
/// with a Latest range makes another request at another time, and two
/// different queries can make the same request. To decide whether to fetch
/// again, compare the requests make_request returns, not the queries.
namespace mov::core::coops {

/// The product a choice is at a datum. The datum is used by water level
/// only: a met product and air gap have none.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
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

/// Whether `choice` takes a datum: whether product_of makes it water
/// level. A met product and air gap take none.
[[nodiscard]] constexpr bool takes_datum(const ProductChoice& choice) noexcept {
  return std::holds_alternative<WaterLevel>(product_of(choice, Datum::stnd));
}

/// The query's state for a CO-OPS station. The datum is a value of its
/// own: it is kept while a met product or air gap is chosen, so choosing
/// water level again brings it back.
struct Query {
  QueryRange range;
  ProductChoice product;
  Required<Datum> datum;
  friend constexpr bool operator==(const Query&, const Query&) = default;
};

/// Why a CO-OPS query makes no request.
using RequestProblem = std::variant<RangeOutOfBounds, NotOffered>;

}  // namespace mov::core::coops

namespace mov::core::usgs {

/// The series of one site as its metadata lists them
/// (UsgsProvider::series): every continuous and daily series. The station
/// catalog's Capabilities<Usgs> hold only the map's series (decision 33),
/// so they are a different type and cannot be passed where the site's
/// series are needed. Built only explicitly, from the fetched set.
class SiteSeries {
 public:
  explicit SiteSeries(SeriesSet series) : caps_{.series = std::move(series)} {}

  [[nodiscard]] const SeriesSet& series() const& noexcept {
    return caps_.series;
  }
  [[nodiscard]] const SeriesSet& series() const&& = delete;
  /// The set as capabilities, for offered().
  [[nodiscard]] const Capabilities<provider::Usgs>& capabilities()
      const& noexcept {
    return caps_;
  }
  [[nodiscard]] const Capabilities<provider::Usgs>& capabilities() const&& =
      delete;

  friend bool operator==(const SiteSeries&, const SiteSeries&) = default;

 private:
  Capabilities<provider::Usgs> caps_;
};

/// The query's state for a USGS site: continuous values of a parameter
/// at a sublocation (choose_series picks it once the site's series are
/// known). Daily values are not asked here: a day range is the site's
/// calendar days, which the core does not derive from instants (decision
/// 34).
struct Query {
  QueryRange range;
  ByParameter series;
  friend bool operator==(const Query&, const Query&) = default;
};

/// Why a USGS query makes no request.
using RequestProblem = std::variant<RangeOutOfBounds, NotOffered>;

}  // namespace mov::core::usgs

namespace mov::core::ndbc {

/// The query's state for an NDBC station: every standard-met column
/// comes in one request, so the column shown is the view's choice, not the
/// query's.
struct Query {
  QueryRange range;
  friend constexpr bool operator==(const Query&, const Query&) = default;
};

}  // namespace mov::core::ndbc

namespace mov::core {

namespace detail {

template <class P>
struct QueryOf;
template <>
struct QueryOf<provider::Coops> {
  using type = coops::Query;
};
template <>
struct QueryOf<provider::Usgs> {
  using type = usgs::Query;
};
template <>
struct QueryOf<provider::Ndbc> {
  using type = ndbc::Query;
};

}  // namespace detail

/// The query of provider P, as Capabilities<P> are its capabilities.
template <Provider P>
using Query = typename detail::QueryOf<P>::type;

/// The CO-OPS request of a query: RangeOutOfBounds, else
/// coops::NotOffered when the station does not offer the product at the
/// query's datum (offered()).
[[nodiscard]] constexpr std::expected<coops::Request, coops::RequestProblem>
make_request(const StationId<provider::Coops>& station,
             const Capabilities<provider::Coops>& caps,
             const coops::Query& query, Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    // A new value, not range.error(): MSVC 19.44 takes copying an empty
    // class out of an expected for a read of an uninitialized symbol in a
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

/// The USGS request of a query: continuous values of its series.
/// RangeOutOfBounds, else usgs::NotOffered with offered()'s reason.
[[nodiscard]] std::expected<usgs::Request, usgs::RequestProblem> make_request(
    const StationId<provider::Usgs>& station, const usgs::SiteSeries& site,
    const usgs::Query& query, Time now);

/// The NDBC request of a query: standard met over its range. Every station
/// is asked; one without the files fails at the fetch.
[[nodiscard]] constexpr std::expected<ndbc::StdMet, RangeOutOfBounds>
make_request(const StationId<provider::Ndbc>& station, const ndbc::Query& query,
             Time now) {
  const auto range = range_at(query.range, now);
  if (not range) {
    return std::unexpected{RangeOutOfBounds{}};  // a new value, as above
  }
  return ndbc::StdMet{.station = station, .range = *range};
}

}  // namespace mov::core
