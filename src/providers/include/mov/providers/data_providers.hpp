// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The three data providers (docs/providers-design.md §6.1): each turns a
// request into a QFuture of its value with the fetch's warnings and
// statistics, or a Failure. Called on the Network's thread only (another
// thread ends the process: qFatal). A result already in the session cache
// comes back as a future of its own copy, made on the pool and finished on
// the Network's thread, as a job's future is.
//
// How a consumer holds a fetch (§6.4), here and in every caller:
// - It attaches one continuation with a context, then(context, f), and
//   keeps the future then() returns. To stop the fetch it calls
//   cancel_unfinished() on that future (chain.hpp: cancelChain() unless it
//   has finished; under Qt 6.11.3 cancelChain() on some finished chains
//   hangs): the cancel reaches the provider's future and its job.
//   Destroying the context drops a continuation not yet run.
// - The continuation takes the future, QFuture<Result<Value>>, and moves
//   the value out with take_finished() (take_finished.hpp, takeResult on a
//   finished future): a continuation that takes the value itself is handed
//   a copy. It runs only when the fetch was not cancelled, so the result is
//   there.
// - A continuation whose context lives on the Network's thread may run
//   inside the job's finish (synchronously), and may start the next fetch.

#include <QFuture>
#include <concepts>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

/// What a provider is: fetch(Request) gives a future of Result<Value>.
template <class P>
concept Fetcher = requires(P& p, typename P::Request r) {
  { p.fetch(std::move(r)) } -> std::same_as<QFuture<Result<typename P::Value>>>;
};

/// A CO-OPS station's series in the product's shape (fetch::coops::Result).
using CoopsValue = core::AtStation<core::StationId<core::provider::Coops>,
                                   fetch::coops::Result>;

class CoopsProvider {
 public:
  using Request = core::coops::Request;
  using Value = CoopsValue;

  explicit CoopsProvider(Network& network) : network_{&network} {}

  [[nodiscard]] QFuture<Result<Value>> fetch(Request request,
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
  using Request = core::usgs::Request;
  using Value = UsgsValue;

  explicit UsgsProvider(Network& network) : network_{&network} {}

  /// Resolves the request to its series (every Primary epoch meeting the
  /// range, decision 37), then fetches and stitches them.
  [[nodiscard]] QFuture<Result<Value>> fetch(Request request,
                                             FetchOptions options = {});

  /// Every continuous and daily series of a site, for the product picker
  /// (§6.6), as a set (a repeated series id fails DuplicateSeries); cached
  /// like results.
  [[nodiscard]] QFuture<Result<core::usgs::SeriesSet>> series(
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
  using Request = core::ndbc::StdMet;
  using Value = NdbcValue;

  explicit NdbcProvider(Network& network) : network_{&network} {}

  [[nodiscard]] QFuture<Result<Value>> fetch(Request request,
                                             FetchOptions options = {});

 private:
  Network* network_;
};

static_assert(Fetcher<CoopsProvider> and Fetcher<UsgsProvider> and
              Fetcher<NdbcProvider>);

}  // namespace mov::providers
