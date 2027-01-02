// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Kartverket end to end against its live API: one gauge's observed values and
// tide tables of a day, with one request.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>

#include "live_client.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/providers/describe.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/test/live.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"

TEST_CASE("live: Kartverket serves a day of Oslo", "[live][kartverket]") {
  mov::test::require_live_api();
  namespace wk = mov::io::wire::kartverket;
  using mov::core::provider::Kartverket;
  using mov::test::must;
  using namespace std::chrono_literals;
  using mov::test::providers::at;

  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<mov::providers::QnamTransport>()};
  mov::providers::GaugeProvider<Kartverket> provider{network};
  const auto got = mov::test::providers::finish(
      provider.fetch(
          {.station = mov::test::providers::station<Kartverket>("OSL"),
           .series = must(mov::core::gauge::SeriesKeys::make(
               {wk::observed_key(), wk::predicted_key()})),
           .range = mov::test::providers::span(at(2026y / 12 / 1),
                                               at(2026y / 12 / 2))},
          {.timeout = 150s}),
      180s);
  REQUIRE(got);
  if (not *got) {
    mov::providers::test::live::skip_if_unreachable(got->error());
    FAIL("fetch failed: " << mov::providers::describe(got->error()));
  }
  const mov::core::gauge::Answer& answer = (*got)->value.data;
  REQUIRE(answer.size() == 2);
  for (const auto& [key, answered] : answer) {
    INFO(key.view());
    CHECK(answered.series.size() == 144);
    CHECK(answered.series.meta().datum() == mov::core::VerticalDatum::cd);
  }
}
