// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Query tab's CO-OPS choice (mov/view/coops_choice.hpp): the defaults
// per station type (docs/gui-design.md section 4.7), the datum menu, edits
// by row, and a refreshed catalog's capabilities.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/core/windows.hpp"
#include "mov/test/must.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace view = mov::view;

using view::CoopsChoice;
using view::EditEffect;

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

core::StationId<core::provider::Coops> station() {
  auto id = core::StationId<core::provider::Coops>::make("8729840");
  REQUIRE(id.has_value());
  return *std::move(id);
}

/// A gauge with every observed series, tide predictions and the tidal
/// datums datums.json lists (with a table).
Caps gauge() {
  Caps c{};
  c.observed = cc::ObservedSet{cc::Observed::six_minute, cc::Observed::hourly,
                               cc::Observed::one_minute};
  c.predictions = cc::Predictions::any_interval;
  c.datums = core::DatumTable{};
  c.datums_offered = cc::DatumSet{cc::Datum::mhhw, cc::Datum::msl,
                                  cc::Datum::mllw, cc::Datum::navd88};
  return c;
}

CoopsChoice started(const Caps& caps) {
  return mov::test::must(CoopsChoice::start(station(), caps));
}

/// The datum and the product label a station starts at.
cc::Datum started_datum(const Caps& caps) {
  const CoopsChoice q = started(caps);
  return q.datum().datum;
}
std::string_view started_product(const Caps& caps) {
  const CoopsChoice q = started(caps);
  return q.product().label;  // static text
}

std::vector<std::string_view> datum_labels(const CoopsChoice& query) {
  std::vector<std::string_view> out;
  for (const view::CoopsDatumRow& row : query.datum_rows()) {
    out.push_back(row.label);
  }
  return out;
}

/// The row of the product menu whose label is `label`.
std::size_t product_row(const CoopsChoice& query, std::string_view label) {
  const auto rows = query.product_rows();
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i].label == label) {
      return i;
    }
  }
  FAIL("no product row " << label);
  return rows.size();
}

std::size_t datum_row(const CoopsChoice& query, cc::Datum datum) {
  const auto rows = query.datum_rows();
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i].datum == datum) {
      return i;
    }
  }
  FAIL("no datum row");
  return rows.size();
}

}  // namespace

TEST_CASE("a gauge starts at observed against predicted, at MLLW",
          "[view][query][coops]") {
  const CoopsChoice q = started(gauge());
  CHECK(q.station() == station());
  CHECK(q.caps() == gauge());
  CHECK(q.product().label == "Observed vs predicted, 6 min");
  CHECK(q.datum().datum == cc::Datum::mllw);
  CHECK(q.datum().detail == "Mean lower low water");
  CHECK(q.datum_applies());
  // The datums the gauge serves, high to low: STND always (it has an
  // observed series), the listed ones.
  CHECK(datum_labels(q) ==
        std::vector<std::string_view>{"MHHW", "MSL", "MLLW", "NAVD88", "STND"});
  CHECK(q.product_rows().size() == view::offered_rows(gauge()).size());
}

TEST_CASE("a gauge without MLLW starts at the next datum of the order",
          "[view][query][coops]") {
  Caps caps = gauge();
  caps.datums_offered = cc::DatumSet{cc::Datum::navd88, cc::Datum::msl};
  CHECK(started_datum(caps) == cc::Datum::msl);
  // No datums.json at all: the station datum it always serves.
  caps.datums = std::nullopt;
  caps.datums_offered = cc::DatumSet{};
  const CoopsChoice q = started(caps);
  CHECK(q.datum().datum == cc::Datum::stnd);
  CHECK(datum_labels(q) == std::vector<std::string_view>{"STND"});
}

TEST_CASE("a gauge without predictions starts at its observed level",
          "[view][query][coops]") {
  Caps caps = gauge();
  caps.predictions = cc::Predictions::none;
  CHECK(started_product(caps) == "Observed water level, 6 min");
  caps.observed = cc::ObservedSet{cc::Observed::hourly};
  CHECK(started_product(caps) == "Observed water level, hourly");
}

TEST_CASE("a met station starts at its first met product",
          "[view][query][coops]") {
  Caps caps{};
  caps.met = cc::MetSet{cc::Met::air_temperature, cc::Met::air_pressure,
                        cc::Met::salinity};
  // Even with harmonic predictions: its sensor first (section 4.7).
  caps.predictions = cc::Predictions::any_interval;
  const CoopsChoice q = started(caps);
  CHECK(q.product().label == "Air pressure");
  CHECK_FALSE(q.datum_applies());
  // Without an observed series it serves MSL alone (no table).
  CHECK(q.datum().datum == cc::Datum::msl);
}

TEST_CASE("an air-gap station starts at air gap", "[view][query][coops]") {
  Caps caps{};
  caps.air_gap = true;
  caps.predictions = cc::Predictions::any_interval;
  const CoopsChoice q = started(caps);
  CHECK(q.product().label == "Air gap");
  CHECK_FALSE(q.datum_applies());
}

TEST_CASE("a prediction-only station starts at its predictions",
          "[view][query][coops]") {
  Caps caps{};
  caps.predictions = cc::Predictions::any_interval;
  // No table: MSL only.
  CoopsChoice q = started(caps);
  CHECK(q.product().label == "Predicted water level, 6 min");
  CHECK(q.datum().datum == cc::Datum::msl);
  CHECK(datum_labels(q) == std::vector<std::string_view>{"MSL"});
  // With a table listing MLLW: MLLW, as for a gauge; every listed datum.
  caps.datums = core::DatumTable{};
  caps.datums_offered =
      cc::DatumSet{cc::Datum::mllw, cc::Datum::msl, cc::Datum::stnd};
  q = started(caps);
  CHECK(q.datum().datum == cc::Datum::mllw);
  CHECK(datum_labels(q) ==
        std::vector<std::string_view>{"MSL", "MLLW", "STND"});
}

TEST_CASE("a station that offers nothing has no choice",
          "[view][query][coops]") {
  CHECK_FALSE(CoopsChoice::start(station(), Caps{}).has_value());
  Caps subordinate{};
  subordinate.predictions = cc::Predictions::hilo_only;
  CHECK_FALSE(CoopsChoice::start(station(), subordinate).has_value());
}

TEST_CASE("the CO-OPS choice is edited by row", "[view][query][coops]") {
  CoopsChoice q = started(gauge());
  const std::size_t hourly_predictions =
      product_row(q, "Predicted water level, hourly");
  CHECK(q.choose_product(hourly_predictions) == EditEffect::request_edited);
  CHECK(q.product().label == "Predicted water level, hourly");
  CHECK(q.product_index() == hourly_predictions);
  CHECK(q.choose_product(hourly_predictions) == EditEffect::unchanged);
  CHECK(q.choose_product(q.product_rows().size()) == EditEffect::no_such_row);
  CHECK(q.product_index() == hourly_predictions);

  const std::size_t navd = datum_row(q, cc::Datum::navd88);
  CHECK(q.choose_datum(navd) == EditEffect::request_edited);
  CHECK(q.datum().label == "NAVD88");
  CHECK(q.datum_index() == navd);
  CHECK(q.choose_datum(navd) == EditEffect::unchanged);
  CHECK(q.choose_datum(q.datum_rows().size()) == EditEffect::no_such_row);

  const core::QueryRange range =
      core::Latest{.span = core::WindowSpan::of<3, std::chrono::days>()};
  CHECK(q.core_query(range) ==
        cc::Query{
            .range = range,
            .product =
                cc::PredictedLevel{.interval = cc::PredictionInterval::sixty},
            .datum = cc::Datum::navd88});
}

TEST_CASE("a met product keeps the datum for when water level comes back",
          "[view][query][coops]") {
  Caps caps = gauge();
  caps.met = cc::MetSet{cc::Met::wind};
  CoopsChoice q = started(caps);
  REQUIRE(q.choose_datum(datum_row(q, cc::Datum::mhhw)) ==
          EditEffect::request_edited);
  REQUIRE(q.choose_product(product_row(q, "Wind")) ==
          EditEffect::request_edited);
  CHECK_FALSE(q.datum_applies());
  CHECK(q.datum().datum == cc::Datum::mhhw);
  // A datum chosen meanwhile is the choice's, not the request's.
  CHECK(q.choose_datum(datum_row(q, cc::Datum::navd88)) ==
        EditEffect::choice_changed);
  REQUIRE(q.choose_product(product_row(q, "Observed water level, 6 min")) ==
          EditEffect::request_edited);
  CHECK(q.datum_applies());
  CHECK(q.datum().datum == cc::Datum::navd88);
}

TEST_CASE("a refreshed catalog keeps the choice where it is still offered",
          "[view][query][coops]") {
  CoopsChoice q = started(gauge());
  REQUIRE(q.choose_product(product_row(q, "Observed water level, hourly")) ==
          EditEffect::request_edited);
  REQUIRE(q.choose_datum(datum_row(q, cc::Datum::navd88)) ==
          EditEffect::request_edited);

  SECTION("unchanged capabilities: the same choice") {
    CHECK(mov::test::must(q.relisted(gauge())) == q);
  }
  SECTION("the datum is gone: the default datum, the product kept") {
    Caps caps = gauge();
    caps.datums_offered = cc::DatumSet{cc::Datum::mllw};
    const CoopsChoice relisted = mov::test::must(q.relisted(caps));
    CHECK(relisted.product().label == "Observed water level, hourly");
    CHECK(relisted.datum().datum == cc::Datum::mllw);
    CHECK(relisted.caps() == caps);
    CHECK(relisted.station() == station());
  }
  SECTION("the product is gone: the default product, the datum kept") {
    Caps caps = gauge();
    caps.observed = cc::ObservedSet{cc::Observed::six_minute};
    const CoopsChoice relisted = mov::test::must(q.relisted(caps));
    CHECK(relisted.product().label == "Observed vs predicted, 6 min");
    CHECK(relisted.datum().datum == cc::Datum::navd88);
  }
  SECTION("nothing offered any more") {
    CHECK_FALSE(q.relisted(Caps{}).has_value());
  }
}
