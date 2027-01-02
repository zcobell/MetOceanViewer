// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

// GaugeProvider's fetch, for the files that instantiate it.

#include <utility>

#include "cached_fetch.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/providers/gauge_provider.hpp"

namespace mov::providers {

template <core::PlainGauge P>
Head<Result<typename GaugeProvider<P>::Value>> GaugeProvider<P>::fetch(
    Request request, FetchOptions options) {
  static_assert(fetch::gauge::Fetched<P>);
  using Plan = typename fetch::gauge::Network<P>::Plan;
  const auto term =
      detail::term_of(fetch::gauge::Network<P>::host(request.station()),
                      request.range().end(), *network_);
  Request key = request;
  auto station = request.station();
  return detail::fetch_as_asked<Plan, Value>(
      *network_, std::move(key), std::move(request), options,
      [station = std::move(station)](core::gauge::Answer&& answer) {
        return Value{.station = station, .data = std::move(answer)};
      },
      term);
}

}  // namespace mov::providers
