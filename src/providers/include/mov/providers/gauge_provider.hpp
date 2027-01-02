// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/station.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/network.hpp"

namespace mov::providers {

/// The data of a plain gauge network: the asked series of one station, each
/// above its own zero, which goes with the values. One fetch gives all of
/// them. Instantiated in src/providers/network/<token>.cpp.
template <core::PlainGauge P>
class GaugeProvider {
 public:
  using Stations = P;
  using Request = core::gauge::Request<P>;
  using Value = core::AtStation<core::StationId<P>, core::gauge::Answer>;

  explicit GaugeProvider(Network& network) : network_{&network} {}

  [[nodiscard]] Head<Result<Value>> fetch(Request request,
                                          FetchOptions options = {});

 private:
  Network* network_;
};

}  // namespace mov::providers
