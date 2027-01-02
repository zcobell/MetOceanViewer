// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The data providers (docs/providers-design.md §6.1; DataProviders below): each
// turns a request into a Head (chain.hpp) of its value with the fetch's
// warnings and statistics, or a Failure. Called on the Network's thread only
// (another thread ends the process: qFatal). A result already in the
// session cache comes back as a Head of its own copy, made on the pool and
// finished on the Network's thread, as a job's is.
//
// How a consumer holds a fetch (§6.4), here and in every caller:
// - keep(head, context, f) attaches f with a context on the Network's
//   thread and returns the KeptChain; KeptChain::cancel() stops the fetch
//   (it reaches the provider's promise and its job). Destroying the
//   context drops a stage not yet run.
// - f takes the future, QFuture<Result<Value>>, and moves the value out
//   with take_finished() (take_finished.hpp, takeResult on a finished
//   future): a stage that takes the value itself is handed a copy. It runs
//   only when the fetch was not cancelled, so the result is there.
// - A stage runs inside the job's finish (synchronously), and may start
//   the next fetch.

#include <QFuture>
#include <concepts>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

/// What a provider is: fetch(Request) gives a Head of Result<Value>.
template <class P>
concept Fetcher = requires(P& p, typename P::Request r) {
  { p.fetch(std::move(r)) } -> std::same_as<Head<Result<typename P::Value>>>;
};

/// A CO-OPS station's series in the product's shape (fetch::coops::Result).
using CoopsValue = core::AtStation<core::StationId<core::provider::Coops>,
                                   fetch::coops::Result>;

class CoopsProvider {
 public:
  /// The catalog provider whose stations it serves.
  using Stations = core::provider::Coops;
  using Request = core::coops::Request;
  using Value = CoopsValue;

  explicit CoopsProvider(Network& network) : network_{&network} {}

  [[nodiscard]] Head<Result<Value>> fetch(Request request,
                                          FetchOptions options = {});

 private:
  Network* network_;
};

/// A USGS site's instantaneous or daily values (decision 34: a daily series
/// is local calendar days, never instants).
using UsgsValue =
    core::AtStation<core::StationId<core::provider::Usgs>,
                    std::variant<core::TimeSeries, core::DailySeries>>;

class UsgsProvider {
 public:
  using Stations = core::provider::Usgs;
  using Request = core::usgs::Request;
  using Value = UsgsValue;

  explicit UsgsProvider(Network& network) : network_{&network} {}

  /// Resolves the request to its series (every Primary epoch meeting the
  /// range, decision 37), then fetches and stitches them.
  [[nodiscard]] Head<Result<Value>> fetch(Request request,
                                          FetchOptions options = {});

  /// Every continuous and daily series of a site, for the product picker
  /// (§6.6), as a set (a repeated series id fails DuplicateSeries); cached
  /// like results.
  [[nodiscard]] Head<Result<core::usgs::SeriesSet>> series(
      const core::StationId<core::provider::Usgs>& station,
      FetchOptions options = {});

 private:
  Network* network_;
};

/// An NDBC station's standard-met columns, keyed by quantity (io::Part:
/// one series per quantity; the station's name and position are its
/// catalog entry's).
using NdbcValue =
    core::AtStation<core::StationId<core::provider::Ndbc>, io::Part>;

class NdbcProvider {
 public:
  using Stations = core::provider::Ndbc;
  using Request = core::ndbc::StdMet;
  using Value = NdbcValue;

  explicit NdbcProvider(Network& network) : network_{&network} {}

  [[nodiscard]] Head<Result<Value>> fetch(Request request,
                                          FetchOptions options = {});

 private:
  Network* network_;
};

namespace detail {

template <class P>
struct DataProviderOf;
template <>
struct DataProviderOf<core::provider::Coops> {
  using type = CoopsProvider;
};
template <>
struct DataProviderOf<core::provider::Usgs> {
  using type = UsgsProvider;
};
template <>
struct DataProviderOf<core::provider::Ndbc> {
  using type = NdbcProvider;
};
template <core::PlainGauge P>
struct DataProviderOf<P> {
  using type = GaugeProvider<P>;
};
template <class P>
using DataProviderFor = typename DataProviderOf<P>::type;

template <class P>
using RequestOf = typename P::Request;
template <class P>
using StationsOf = typename P::Stations;

}  // namespace detail

/// The data providers, in the order of core::Networks.
using DataProviders = core::map_types<core::Networks, detail::DataProviderFor>;
/// Those of the networks that the app shows (core::AppNetworks).
using AppProviders =
    core::map_types<core::AppNetworks, detail::DataProviderFor>;

/// Each data provider's Request, in DataProviders' order.
using DataRequests = core::map_types<DataProviders, detail::RequestOf>;

static_assert(core::all_unique<DataProviders>,
              "DataProviders lists each provider once");
static_assert(core::all_unique<DataRequests>,
              "no two data providers serve one request type");
static_assert(core::all_of_types(DataProviders{},
                                 []<class P>() { return Fetcher<P>; }),
              "every data provider is a Fetcher");
static_assert(std::same_as<core::ProviderRequest,
                           core::apply_types<DataRequests, std::variant>>,
              "core::ProviderRequest has one alternative per data provider, in "
              "DataProviders' order");
static_assert(std::same_as<core::map_types<DataProviders, detail::StationsOf>,
                           io::CatalogProviders>,
              "DataProviders serves the stations of io::CatalogProviders, one "
              "provider per catalog, in its order");

/// The data provider of DataProviders that serves a request of type R.
template <core::listed_in<DataRequests> R>
using ProviderFor =
    core::type_at<DataProviders, core::index_of_type<DataRequests, R>>;

/// One reference per data provider of the app, in AppProviders' order: what it
/// fetches through (the composition's providers, or a test's). Rebinds on
/// assignment, as a reference_wrapper does: never assigns through to a
/// provider.
using AppProviderRefs =
    core::apply_types<core::map_types<AppProviders, std::reference_wrapper>,
                      std::tuple>;

/// The provider P of `refs`.
template <core::listed_in<AppProviders> P>
[[nodiscard]] P& provider(const AppProviderRefs& refs) noexcept {
  return std::get<std::reference_wrapper<P>>(refs).get();
}

/// The provider of `refs` that serves `request`'s alternative R.
template <core::listed_in<DataRequests> R>
[[nodiscard]] ProviderFor<R>& provider_for(const AppProviderRefs& refs,
                                           const R& /*request*/) noexcept {
  return provider<ProviderFor<R>>(refs);
}

}  // namespace mov::providers
