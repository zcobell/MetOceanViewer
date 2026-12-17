// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the catalog layers' tests share (docs/gui-design.md §4.5, §5.2):
// catalogs from text, layers built from them, NDBC's recorded station list
// as a transport's answer, and the services of a refresh over a
// FakeTransport with a ManualTime.

#include <QByteArray>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/catalog_refresher.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::test::app {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeResponse;
using mov::test::providers::HttpRequest;

/// A catalog file's text: `stations` (JSON objects, comma-separated) of
/// `provider`, generated at `generated` (YYYY-MM-DDThh:mm:ssZ).
[[nodiscard]] inline std::string catalog_text(std::string_view provider,
                                              std::string_view generated,
                                              std::string_view stations) {
  return std::string{
             R"({"format":"metoceanviewer-stations","version":"1.0","provider":")"} +
         std::string{provider} + R"(","generated":")" + std::string{generated} +
         R"(","sources":[],"stations":[)" + std::string{stations} + "]}";
}

/// The catalog of P in `text`; REQUIREs that it reads.
template <io::CatalogProvider P>
[[nodiscard]] std::shared_ptr<const io::Catalog<P>> catalog_of(
    std::string_view text) {
  auto read = io::parse_station_catalog(
      text, core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* catalog = std::get_if<io::Catalog<P>>(&read->value);
  REQUIRE(catalog != nullptr);
  return std::make_shared<const io::Catalog<P>>(std::move(*catalog));
}

/// The layer of `catalog`, built here (the tests' thread).
template <io::CatalogProvider P>
[[nodiscard]] mov::app::SharedLayer<P> layer_of(
    std::shared_ptr<const io::Catalog<P>> catalog) {
  auto built = mov::app::build_layer<P>(std::move(catalog));
  REQUIRE(built.has_value());
  return *std::move(built);
}

template <io::CatalogProvider P>
[[nodiscard]] view::StationRef ref(std::string_view id) {
  return view::CatalogRef<P>{.id = mov::test::providers::station<P>(id)};
}

/// NDBC's recorded station list (15 stations, 41002 among them).
[[nodiscard]] inline FakeResponse active_stations(const HttpRequest& /*r*/) {
  return FakeResponse{
      .what =
          FakeAnswer{.body = QByteArray::fromStdString(mov::test::read_bytes(
                         mov::test::fixture("io/ndbc/activestations.xml"))),
                     .content_type = "text/xml"}};
}

/// Two NDBC stations generated 2026-10-01: 41002, which the recorded list
/// has, and ZZZZ1, which it does not.
[[nodiscard]] inline std::shared_ptr<const io::NdbcCatalog>
two_ndbc_stations() {
  return catalog_of<Ndbc>(catalog_text(
      "ndbc", "2026-10-01T00:00:00Z",
      R"({"id":"41002","name":"a","lon":-76.3382,"lat":33.3606,"ndbc":{"platform_type":"buoy"}},
{"id":"ZZZZ1","name":"b","lon":-80,"lat":30,"ndbc":{"platform_type":"fixed"}})"));
}

/// The parts of AppServices a refresh uses, over a FakeTransport whose
/// clock reads 2026-11-15 (after every test catalog), with a ManualTime.
struct RefreshRig {
  explicit RefreshRig(mov::test::providers::FakeTransport::Script script)
      : fake{mov::test::providers::fake_network(
            std::move(script), mov::providers::NetworkOptions{
                                   .clock_start = mov::test::providers::at(
                                       std::chrono::year{2026} / 11 / 15)})} {}

  mov::test::ScratchDir dir;
  mov::test::ManualTime time{
      mov::test::providers::at(std::chrono::year{2026} / 11 / 15)};
  mov::test::providers::FakeNetwork fake;
  mov::providers::CatalogStore store{*fake.network, dir / "stations"};
  mov::app::NotificationListModel toasts{time};
  mov::app::StationLayers layers;
  mov::app::CatalogRefresher refresher{store, layers, toasts, time};
};

}  // namespace mov::test::app
