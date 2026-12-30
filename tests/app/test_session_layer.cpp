// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A layer of stations as it is in the application (mov/app/project_layer.hpp)
// and in a session (mov/io/session.hpp; docs/session-format.md section 3.1):
// one is the other, with every setting of it. to_file and from_file are for
// the application's own save to take.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/project_layer.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/station_settings.hpp"
#include "project_layer_fixtures.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using mov::test::must;

[[nodiscard]] io::SessionRole to_file(view::LayerRole role) {
  switch (role) {
    case view::LayerRole::model:
      return io::SessionRole::model;
    case view::LayerRole::observations:
      return io::SessionRole::observations;
  }
  std::unreachable();
}
[[nodiscard]] view::LayerRole from_file(io::SessionRole role) {
  switch (role) {
    case io::SessionRole::model:
      return view::LayerRole::model;
    case io::SessionRole::observations:
      return view::LayerRole::observations;
  }
  std::unreachable();
}

[[nodiscard]] io::SessionColor to_file(const view::LayerColor& color) {
  return std::visit(
      core::Overloaded{[](view::PaletteSlot slot) -> io::SessionColor {
                         return io::PaletteColor{
                             .slot = static_cast<std::uint8_t>(slot.index())};
                       },
                       [](view::OwnColor own) -> io::SessionColor {
                         return io::RgbColor{.red = own.red,
                                             .green = own.green,
                                             .blue = own.blue};
                       }},
      color);
}
/// A slot that the palette does not have is the first of it.
[[nodiscard]] view::LayerColor from_file(const io::SessionColor& color) {
  return std::visit(
      core::Overloaded{[](io::PaletteColor saved) -> view::LayerColor {
                         return view::PaletteSlot::make(saved.slot)
                             .value_or(must(view::PaletteSlot::make(0)));
                       },
                       [](io::RgbColor saved) -> view::LayerColor {
                         return view::OwnColor{.red = saved.red,
                                               .green = saved.green,
                                               .blue = saved.blue};
                       }},
      color);
}

[[nodiscard]] io::LineStyle to_file(view::LineStyle line) {
  switch (line) {
    case view::LineStyle::solid:
      return io::LineStyle::solid;
    case view::LineStyle::long_dashes:
      return io::LineStyle::long_dashes;
    case view::LineStyle::dotted:
      return io::LineStyle::dotted;
  }
  std::unreachable();
}
[[nodiscard]] view::LineStyle from_file(io::LineStyle line) {
  switch (line) {
    case io::LineStyle::solid:
      return view::LineStyle::solid;
    case io::LineStyle::long_dashes:
      return view::LineStyle::long_dashes;
    case io::LineStyle::dotted:
      return view::LineStyle::dotted;
  }
  std::unreachable();
}

/// `layer`, which is one of stations. The application does not keep the name
/// of its file apart from the layer's own: `source` is that.
[[nodiscard]] io::SessionLayer to_file(const app::ProjectLayer& layer,
                                       std::string_view source) {
  const auto& stations = std::get<app::StationLayer>(layer.content);
  return {.name = core::StationText::make(layer.name.toStdString()).value(),
          .source = core::StationText::make(std::string{source}).value(),
          .shown = layer.shown,
          .data = io::SessionStations{
              .kind = stations.data()->kind,
              .role = to_file(stations.set().role),
              .color = to_file(stations.set().color),
              .line = to_file(stations.set().line),
              .settings = stations.set().series,
              .table = must(core::Shared<core::StationTable>::of(
                  stations.data()->table))}};
}
/// The layer that `saved`, one of stations, is as layer `id`: what is made of
/// its table is made anew, and so are its ids.
[[nodiscard]] app::ProjectLayer from_file(const io::SessionLayer& saved,
                                          view::LayerId id) {
  const auto& stations = std::get<io::SessionStations>(saved.data);
  auto content = app::build_station_content(
      id, stations.kind.value_or(io::FileType::station_netcdf),
      stations.table.pointer());
  REQUIRE(content.has_value());
  // The session's settings are made for its table: they fit.
  auto layer = app::StationLayer::make(
      *std::move(content), from_file(stations.role), from_file(stations.color),
      from_file(stations.line), stations.settings.fields());
  REQUIRE(layer.has_value());
  const std::string_view name = saved.name.view();
  return {.id = id,
          .name = QString::fromUtf8(name.data(),
                                    static_cast<qsizetype>(name.size())),
          .shown = saved.shown,
          .content = *std::move(layer)};
}

/// As the settings of one layer in a file, and read from it.
[[nodiscard]] io::SessionLayer through_a_file(const io::SessionLayer& layer) {
  auto session = io::read_session(
      mov::test::fixture("io/session/smallest.jsonl"), io::ReadContext{});
  REQUIRE(session.has_value());
  session->value.work.layers = {layer};
  const auto text = io::format_session(session->value);
  REQUIRE(text.has_value());
  const auto read =
      io::parse_session(std::as_bytes(std::span{*text}), io::ReadContext{});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  REQUIRE(read->value.work.layers.size() == 1);
  return read->value.work.layers.front();
}

/// Of mov::test::app::run_table(): each statement, and each kind of shift.
[[nodiscard]] core::SeriesSettings::Fields every_setting() {
  using namespace std::chrono_literals;
  const auto meters = [](double by) {
    return core::Length::in(by, core::LengthUnit::meter);
  };
  return {.later = -6h,
          .columns = {
              {.shift = core::Rebase{.from = core::VerticalDatum::navd88,
                                     .by = meters(0.11),
                                     .onto = core::VerticalDatum::msl}},
              {.shift =
                   core::PlainOffset{
                       .by = -1.5, .unit = core::SpeedUnit::meter_per_second}},
              {.stated = {.quantity = core::Quantity::water_level_prediction,
                          .unit = core::LengthUnit::foot,
                          .datum = core::VerticalDatum::mllw},
               .shift = core::Raise{
                   .by = core::Length::in(0.4, core::LengthUnit::foot)}}}};
}

}  // namespace

TEST_CASE("a layer of stations is itself after a session, with every setting",
          "[app][layer_settings][session]") {
  constexpr view::OwnColor own{.red = 0, .green = 128, .blue = 255};
  const auto role =
      GENERATE(view::LayerRole::model, view::LayerRole::observations);
  const view::LayerColor color =
      GENERATE_COPY(view::LayerColor{must(view::PaletteSlot::make(2))},
                    view::LayerColor{own});
  const auto line =
      GENERATE(view::LineStyle::solid, view::LineStyle::long_dashes,
               view::LineStyle::dotted);
  const auto table = mov::test::app::run_table();
  const core::SeriesSettings::Fields fields = GENERATE_COPY(
      every_setting(), core::SeriesSettings::as_read(table->schema()).fields());
  const app::ProjectLayer before{
      .id = view::LayerId{3},
      .name = QStringLiteral("Ike, Lauf 3 \u00e9"),
      .shown = GENERATE(true, false),
      .content = app::StationLayer::make(
                     app::build_station_content(
                         view::LayerId{3}, io::FileType::adcirc_netcdf, table)
                         .value(),
                     role, color, line, fields)
                     .value()};

  const io::SessionLayer saved = to_file(before, "fort.61.nc");
  const io::SessionLayer read = through_a_file(saved);
  CHECK(read == saved);
  const app::ProjectLayer after = from_file(read, view::LayerId{8});

  CHECK(after.name == before.name);
  CHECK(after.shown == before.shown);
  const auto& was = std::get<app::StationLayer>(before.content);
  const auto& is = std::get<app::StationLayer>(after.content);
  CHECK(is.set() == was.set());
  CHECK(is.set().series.fields() == fields);
  CHECK(is.data()->kind == was.data()->kind);
  CHECK(*is.data()->table == *was.data()->table);
  // Its place in the application is its own.
  CHECK(is.id() == view::LayerId{8});
}
