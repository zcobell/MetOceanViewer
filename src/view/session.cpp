// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/session.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/detail/station_names.hpp"
#include "mov/io/error.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/read.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::view {

namespace {

// ---- Words that both sides have. No switch has a default, so that a new
// enumerator does not compile until it is here. -------------------------------

[[nodiscard]] io::SessionRole to_file(LayerRole role) {
  switch (role) {
    case LayerRole::model:
      return io::SessionRole::model;
    case LayerRole::observations:
      return io::SessionRole::observations;
  }
  std::unreachable();
}
[[nodiscard]] LayerRole from_file(io::SessionRole role) {
  switch (role) {
    case io::SessionRole::model:
      return LayerRole::model;
    case io::SessionRole::observations:
      return LayerRole::observations;
  }
  std::unreachable();
}

[[nodiscard]] io::LineStyle to_file(LineStyle line) {
  switch (line) {
    case LineStyle::solid:
      return io::LineStyle::solid;
    case LineStyle::long_dashes:
      return io::LineStyle::long_dashes;
    case LineStyle::dotted:
      return io::LineStyle::dotted;
  }
  std::unreachable();
}

[[nodiscard]] io::DatumPickedBy to_file(DatumBy by) {
  switch (by) {
    case DatumBy::by_default:
      return io::DatumPickedBy::by_default;
    case DatumBy::follows_run:
      return io::DatumPickedBy::follows_run;
    case DatumBy::user:
      return io::DatumPickedBy::user;
  }
  std::unreachable();
}
[[nodiscard]] DatumBy from_file(io::DatumPickedBy by) {
  switch (by) {
    case io::DatumPickedBy::by_default:
      return DatumBy::by_default;
    case io::DatumPickedBy::follows_run:
      return DatumBy::follows_run;
    case io::DatumPickedBy::user:
      return DatumBy::user;
  }
  std::unreachable();
}

[[nodiscard]] io::AnswerRole to_file(InputRole role) {
  switch (role) {
    case InputRole::observed:
      return io::AnswerRole::observed;
    case InputRole::predicted:
      return io::AnswerRole::predicted;
    case InputRole::other:
    case InputRole::model:  // a run is read from its file, not answered
      return io::AnswerRole::other;
  }
  std::unreachable();
}
[[nodiscard]] InputRole from_file(io::AnswerRole role) {
  switch (role) {
    case io::AnswerRole::observed:
      return InputRole::observed;
    case io::AnswerRole::predicted:
      return InputRole::predicted;
    case io::AnswerRole::other:
      return InputRole::other;
  }
  std::unreachable();
}

[[nodiscard]] io::SeriesMeasure to_file(SeriesMeasure measure) {
  switch (measure) {
    case SeriesMeasure::observed:
      return io::SeriesMeasure::observed;
    case SeriesMeasure::predicted:
      return io::SeriesMeasure::predicted;
    case SeriesMeasure::residual:
      return io::SeriesMeasure::residual;
  }
  std::unreachable();
}
[[nodiscard]] SeriesMeasure from_file(io::SeriesMeasure measure) {
  switch (measure) {
    case io::SeriesMeasure::observed:
      return SeriesMeasure::observed;
    case io::SeriesMeasure::predicted:
      return SeriesMeasure::predicted;
    case io::SeriesMeasure::residual:
      return SeriesMeasure::residual;
  }
  std::unreachable();
}

[[nodiscard]] io::SessionColor to_file(const LayerColor& color) {
  return std::visit(
      core::Overloaded{[](PaletteSlot slot) -> io::SessionColor {
                         return io::PaletteColor{
                             .slot = static_cast<std::uint8_t>(slot.index())};
                       },
                       [](OwnColor own) -> io::SessionColor {
                         return io::RgbColor{.red = own.red,
                                             .green = own.green,
                                             .blue = own.blue};
                       }},
      color);
}
/// nullopt for a slot that the palette does not have.
[[nodiscard]] std::optional<LayerColor> from_file(
    const io::SessionColor& color) {
  return std::visit(
      core::Overloaded{
          [](io::PaletteColor saved) {
            return PaletteSlot::make(saved.slot)
                .transform([](PaletteSlot slot) { return LayerColor{slot}; });
          },
          [](io::RgbColor saved) {
            return std::optional{LayerColor{OwnColor{
                .red = saved.red, .green = saved.green, .blue = saved.blue}}};
          }},
      color);
}

// ---- Texts ------------------------------------------------------------------

[[nodiscard]] core::StationText text_of(std::string_view name) {
  const core::StationText text = io::detail::replace_invalid_utf8(name).text;
  // Cut between two characters, it is text still.
  return core::StationText::make(
             std::string{io::detail::truncate_utf8(
                 text.view(), io::session_limits::string_bytes)})
      .value();
}

/// The name of a file, and nothing that could be a path.
[[nodiscard]] core::StationText file_name_of(std::string_view name) {
  std::string plain{name};
  std::ranges::replace_if(
      plain, [](char c) { return c == '/' or c == '\\'; }, '_');
  return text_of(plain);
}

// ---- Stations ---------------------------------------------------------------

// So whatever a reader gives is one.
static_assert(PairingTolerance::min == 1 and
              PairingTolerance::max == io::session_limits::tolerance);

/// The layers of a state by their place, to name them in a file.
class Places {
 public:
  explicit Places(std::span<const LayerState> layers) : layers_{layers} {}

  [[nodiscard]] std::optional<io::LayerIndex> layer(LayerId id) const {
    const auto found = std::ranges::find(layers_, id, &LayerState::id);
    return found != layers_.end()
               ? std::optional{io::LayerIndex{
                     static_cast<std::size_t>(found - layers_.begin())}}
               : std::nullopt;
  }
  /// The layer `id` of stations that is a run.
  [[nodiscard]] std::optional<io::LayerIndex> run(LayerId id) const {
    return layer(id).and_then([this](io::LayerIndex at) {
      const auto* const stations =
          std::get_if<StationsLayer>(&layers_[at.value()].content);
      return stations != nullptr and stations->set.role == LayerRole::model
                 ? std::optional{at}
                 : std::nullopt;
    });
  }
  [[nodiscard]] std::optional<io::LayerStation> station(
      const ProjectStationRef& ref) const {
    return layer(ref.layer).transform([&ref](io::LayerIndex at) {
      return io::LayerStation{.layer = at,
                              .station = core::StationIndex{ref.station}};
    });
  }

 private:
  std::span<const LayerState> layers_;
};

[[nodiscard]] io::CoopsPick pick_of(const CoopsWish& wish) {
  const auto& [product, datum, by] = wish;
  return {.product = product, .datum = datum, .datum_by = to_file(by)};
}
[[nodiscard]] CoopsWish wish_of(const io::CoopsPick& pick) {
  const auto& [product, datum, by] = pick;
  return {.product = product, .datum = datum, .datum_by = from_file(by)};
}

[[nodiscard]] io::NdbcStation buoy_of(const NdbcChoice& choice) {
  const auto& [station, column] = choice;
  return {.id = station, .column = column.transform([](NdbcColumn of) {
            return quantity_of(of);
          })};
}

/// nullopt for a station of a layer that is gone.
[[nodiscard]] std::optional<io::StationPick> to_file(const SavedChoice& choice,
                                                     const Places& places) {
  using Pick = std::optional<io::StationPick>;
  // Members by name in each of these, so that a new one is not forgotten.
  return std::visit(
      core::Overloaded{[](const SavedCoops& s) -> Pick {
                         const auto& [station, wish] = s;
                         return io::CoopsStation{
                             .id = station, .pick = wish.transform(pick_of)};
                       },
                       [](const SavedUsgs& s) -> Pick {
                         const auto& [station, series, by] = s;
                         return io::UsgsStation{
                             .id = station,
                             .pick = series.transform(
                                 [&by](const core::usgs::ByParameter& chosen) {
                                   return io::UsgsPick{.series = chosen,
                                                       .datum_by = to_file(by)};
                                 })};
                       },
                       [](const NdbcChoice& s) -> Pick { return buoy_of(s); },
                       [&places](const ProjectStation& s) -> Pick {
                         const auto& [ref] = s;
                         return places.station(ref);
                       }},
      choice);
}

/// The menu's column of a quantity, which a file can have of any.
[[nodiscard]] std::optional<NdbcColumn> column_of(core::Quantity quantity) {
  return row_of(ndbc_column_menu, quantity, &NdbcColumnRow::quantity)
      .transform([](std::size_t row) { return ndbc_column_menu[row].column; });
}

[[nodiscard]] NdbcChoice buoy_from(const io::NdbcStation& buoy) {
  const auto& [id, column] = buoy;
  return {.station = id, .column = column.and_then(column_of)};
}
/// Whether the menu lacks the column that `buoy` has.
[[nodiscard]] bool loses_column(const io::NdbcStation& buoy) {
  return buoy.column and not column_of(*buoy.column);
}

[[nodiscard]] ProjectStationRef from_file(const io::LayerStation& station,
                                          std::span<const LayerId> layers) {
  return {.layer = layers[station.layer.value()],
          .station = static_cast<std::uint32_t>(station.station.value())};
}

[[nodiscard]] SavedChoice from_file(const io::StationPick& pick,
                                    std::span<const LayerId> layers) {
  return std::visit(
      core::Overloaded{
          [](const io::CoopsStation& s) -> SavedChoice {
            const auto& [id, picked] = s;
            return SavedCoops{.station = id, .wish = picked.transform(wish_of)};
          },
          [](const io::UsgsStation& s) -> SavedChoice {
            const auto& [id, picked] = s;
            if (not picked) {
              return SavedUsgs{.station = id, .series = std::nullopt};
            }
            const auto& [series, by] = *picked;
            return SavedUsgs{
                .station = id, .series = series, .datum_by = from_file(by)};
          },
          [](const io::NdbcStation& s) -> SavedChoice { return buoy_from(s); },
          [layers](const io::LayerStation& s) -> SavedChoice {
            return ProjectStation{.ref = from_file(s, layers)};
          }},
      pick);
}

/// nullopt for a station of a layer that is gone, or is a run's: a partner is
/// what was observed.
[[nodiscard]] std::optional<io::SessionStation> partner_to_file(
    const StationRef& partner, const Places& places) {
  return std::visit(
      core::Overloaded{
          []<io::CatalogProvider P>(const CatalogRef<P>& ref)
              -> std::optional<io::SessionStation> { return ref.id; },
          [&places](const ProjectStationRef& ref)
              -> std::optional<io::SessionStation> {
            return places.run(ref.layer) ? std::nullopt : places.station(ref);
          }},
      partner);
}

// ---- The parts of the work --------------------------------------------------

[[nodiscard]] io::SessionStations to_file(const StationsLayer& layer) {
  const auto& [role, color, line, series] = layer.set;
  const auto& [kind, table] = layer.data;
  return {.kind = kind,
          .role = to_file(role),
          .color = to_file(color),
          .line = to_file(line),
          .settings = series,
          .table = table};
}
[[nodiscard]] io::SessionMarks to_file(const MarksLayer& layer) {
  using Marks = std::vector<core::HighWaterMark>;
  const auto& [classes, plot] = layer.set;
  const auto& [intercept, band] = plot;
  // The file's name is the layer's source.
  const auto& [file, marks, unit] = *layer.data;
  const auto vector =
      core::Shared<Marks>::of({layer.data.pointer(), std::addressof(marks)});
  return {.unit = unit,
          .classes = classes,
          .intercept = intercept,
          .band = band,
          // The vector, kept by its content.
          // It is there, as the data are.
          // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
          .marks = vector.value()};
}
[[nodiscard]] io::SessionLayer to_file(const LayerState& layer) {
  using Out = std::variant<io::SessionStations, io::SessionMarks>;
  const auto& [id, name, source, shown, content] = layer;
  return {.name = text_of(name),
          .source = file_name_of(source),
          .shown = shown,
          .data = std::visit([](const auto& of) -> Out { return to_file(of); },
                             content)};
}

/// That the color of `layer` is not in the palette; nullopt when it is.
[[nodiscard]] std::optional<io::Warning> lost_color(
    const io::SessionLayer& layer) {
  const auto* const stations = std::get_if<io::SessionStations>(&layer.data);
  if (stations == nullptr or from_file(stations->color)) {
    return std::nullopt;
  }
  return io::Warning{.code = io::WarningCode::newer_content_ignored,
                     .subject = std::string{layer.name.view()}};
}

[[nodiscard]] StationsLayer from_file(const io::SessionStations& stations) {
  const auto& [kind, role, color, line, settings, table] = stations;
  return {.set = {.role = from_file(role),
                  .color = from_file(color).value_or(next_palette_slot({})),
                  .line = line_style_of(line),
                  .series = settings},
          .data = {.kind = kind, .table = table}};
}
/// `source` is the name of the file that they came from.
[[nodiscard]] MarksLayer from_file(const io::SessionMarks& of,
                                   std::string source) {
  const auto& [unit, classes, intercept, band, marks] = of;
  return {.set = {.classes = classes,
                  .plot = {.intercept = intercept, .band = band}},
          .data = core::Shared{HwmContent{
              .file = std::move(source), .marks = *marks, .unit = unit}}};
}
[[nodiscard]] LayerState from_file(const io::SessionLayer& layer, LayerId id) {
  using Content = std::variant<StationsLayer, MarksLayer>;
  const auto& [name, source, shown, data] = layer;
  const std::string file{source.view()};
  return {.id = id,
          .name = std::string{name.view()},
          .source = file,
          .shown = shown,
          .content = std::visit(
              core::Overloaded{[](const io::SessionStations& s) -> Content {
                                 return from_file(s);
                               },
                               [&file](const io::SessionMarks& m) -> Content {
                                 return from_file(m, file);
                               }},
              data)};
}

[[nodiscard]] io::SessionPairing to_file(const PairingWork& pairing,
                                         const Places& places) {
  const auto& [tolerance, manual, against_tide] = pairing;
  io::SessionPairing out{.tolerance =
                             tolerance.transform(&PairingTolerance::meters)};
  using Row = io::ManualPairs::value_type;
  const auto row_of_pair = [&places](const auto& pair) -> std::optional<Row> {
    const auto& [run, partner] = pair;
    const auto station = places.station(run);
    if (not station) {
      return std::nullopt;
    }
    if (not partner) {
      return Row{*station, std::nullopt};  // the user wants none
    }
    return partner_to_file(*partner, places)
        .and_then([&](const io::SessionStation& with) -> std::optional<Row> {
          if (with == io::SessionStation{*station}) {
            return std::nullopt;
          }
          return Row{*station, with};
        });
  };
  const std::vector<Row> rows = core::filter_map(manual, row_of_pair);
  out.manual.insert(rows.begin(), rows.end());
  const std::vector<io::LayerIndex> runs = core::filter_map(
      against_tide, [&places](LayerId run) { return places.run(run); });
  out.against_tide.insert(runs.begin(), runs.end());
  return out;
}

[[nodiscard]] PairingWork from_file(const io::SessionPairing& pairing,
                                    std::span<const LayerId> layers) {
  const auto& [tolerance, manual, against_tide] = pairing;
  PairingWork out{.tolerance = tolerance.and_then(&PairingTolerance::make)};
  const auto station_of = [layers](const io::SessionStation& station) {
    return std::visit(
        core::Overloaded{[layers](const io::LayerStation& s) -> StationRef {
                           return from_file(s, layers);
                         },
                         []<core::Provider P>(const core::StationId<P>& id)
                             -> StationRef { return CatalogRef<P>{.id = id}; }},
        station);
  };
  std::ranges::transform(manual, std::inserter(out.manual, out.manual.end()),
                         [&](const auto& pair) {
                           return ManualPairs::value_type{
                               from_file(pair.first, layers),
                               pair.second.transform(station_of)};
                         });
  std::ranges::transform(
      against_tide, std::inserter(out.against_tide, out.against_tide.end()),
      [layers](io::LayerIndex run) { return layers[run.value()]; });
  return out;
}

/// Of a run that is not there, or is none, it is Observed.
[[nodiscard]] io::SessionMeasure to_file(const Measure& measure,
                                         const Places& places) {
  const auto of_run = [&places](LayerId layer, auto made) {
    const std::optional<io::LayerIndex> run = places.run(layer);
    return run ? io::SessionMeasure{made(*run)}
               : io::SessionMeasure{io::SeriesMeasure::observed};
  };
  return std::visit(
      core::Overloaded{
          [](SeriesMeasure own) { return io::SessionMeasure{to_file(own)}; },
          [&](ModelMeasure of) {
            return of_run(of.layer, [](io::LayerIndex run) {
              return io::ModelMeasure{.layer = run};
            });
          },
          [&](ModelMinusObserved of) {
            return of_run(of.layer, [](io::LayerIndex run) {
              return io::ModelMinusObserved{.layer = run};
            });
          }},
      measure);
}
[[nodiscard]] Measure from_file(const io::SessionMeasure& measure,
                                std::span<const LayerId> layers) {
  return std::visit(
      core::Overloaded{
          [](io::SeriesMeasure own) { return Measure{from_file(own)}; },
          [layers](io::ModelMeasure of) {
            return Measure{ModelMeasure{.layer = layers[of.layer.value()]}};
          },
          [layers](io::ModelMinusObserved of) {
            return Measure{
                ModelMinusObserved{.layer = layers[of.layer.value()]}};
          }},
      measure);
}

/// Whether `compare` shows a layer as a run that is none. A file can say so:
/// the reader asks for a layer of stations alone.
[[nodiscard]] bool compares_no_run(const io::SessionCompare& compare,
                                   std::span<const io::SessionLayer> layers) {
  return std::visit(
      core::Overloaded{[](io::SeriesMeasure) { return false; },
                       [layers](const auto& model) {
                         const auto* const stations =
                             std::get_if<io::SessionStations>(
                                 &layers[model.layer.value()].data);
                         return stations == nullptr or
                                stations->role != io::SessionRole::model;
                       }},
      compare.measure);
}

/// nullopt without a station.
[[nodiscard]] std::optional<io::SessionCompare> to_file(
    const CompareWork& compare, const Places& places) {
  const auto& [range, measure, members] = compare;
  io::SessionCompare out{.range = range, .measure = to_file(measure, places)};
  std::ranges::transform(
      members, out.members.begin(),
      [&places](const std::optional<ComparedWork>& member) {
        return member.and_then([&places](const ComparedWork& m) {
          const auto& [choice, shown] = m;
          return to_file(choice, places)
              .transform([was_shown = shown](const io::StationPick& pick) {
                return io::ComparedStation{.station = pick, .shown = was_shown};
              });
        });
      });
  const bool any = std::ranges::any_of(
      out.members, [](const auto& member) { return member.has_value(); });
  return any ? std::optional{std::move(out)} : std::nullopt;
}

[[nodiscard]] CompareWork from_file(const io::SessionCompare& compare,
                                    std::span<const LayerId> layers) {
  const auto& [range, measure, members] = compare;
  CompareWork out{.range = range, .measure = from_file(measure, layers)};
  std::ranges::transform(
      members, out.members.begin(),
      [layers](const std::optional<io::ComparedStation>& member) {
        return member.transform([layers](const io::ComparedStation& m) {
          const auto& [station, shown] = m;
          return ComparedWork{.choice = from_file(station, layers),
                              .shown = shown};
        });
      });
  return out;
}

// ---- The look ---------------------------------------------------------------

[[nodiscard]] io::CompareLook to_file(const CompareLook& look,
                                      const io::SessionCompare& compare) {
  const auto& [at, highlighted, comparing] = look;
  return {.at = at.and_then([&compare](const core::TimeRange& was) {
            return core::ResolvedRange::make(compare.range, was)
                       ? std::optional{was}
                       : std::nullopt;
          }),
          .highlighted = highlighted.and_then([&compare](CompareSlot slot) {
            return compare.members.at(slot.index())
                       ? std::optional{slot.index()}
                       : std::nullopt;
          }),
          .comparing = comparing};
}
[[nodiscard]] CompareLook from_file(const io::CompareLook& look) {
  const auto& [at, highlighted, comparing] = look;
  return {.at = at,
          .highlighted = highlighted.and_then(&CompareSlot::make),
          .comparing = comparing};
}

/// `compared` is Compare as the file has it.
[[nodiscard]] io::SessionView to_file(
    const SessionLook& look, const Places& places,
    const std::optional<io::SessionCompare>& compared) {
  using Pick = std::variant<io::StationPick, io::LayerMark>;
  const auto pick_of_selected = core::Overloaded{
      [&places](const SavedChoice& station) {
        return to_file(station, places)
            .transform([](const io::StationPick& pick) { return Pick{pick}; });
      },
      [&places](const HwmRef& ref) {
        const auto& [layer, mark] = ref;
        return places.layer(layer).transform([id = mark](io::LayerIndex at) {
          return Pick{io::LayerMark{.layer = at, .mark = id}};
        });
      }};
  const auto& [camera, range, selected, window, compare, picked_datum] = look;
  return {.camera = {.center = camera.center(), .zoom = camera.zoom_level()},
          .range = range,
          .selected = selected.and_then(
              [&](const auto& of) { return std::visit(pick_of_selected, of); }),
          .window = window,
          .compare = compared.transform([&](const io::SessionCompare& of) {
            return to_file(compare.value_or(CompareLook{}), of);
          }),
          .picked_datum = picked_datum};
}

/// A zoom that no map has is the nearest that one has.
[[nodiscard]] CameraPosition from_file(const io::SessionCamera& camera) {
  return CameraPosition::make(
             {.lat = camera.center.lat(), .lon = camera.center.lon()},
             std::clamp(camera.zoom, 0.0, CameraPosition::max_zoom_level))
      .value_or(home_camera());
}

[[nodiscard]] SessionLook from_file(const io::SessionView& view,
                                    std::span<const LayerId> layers) {
  using Pick = std::variant<SavedChoice, HwmRef>;
  const auto selected_of = core::Overloaded{
      [layers](const io::StationPick& pick) {
        return Pick{from_file(pick, layers)};
      },
      [layers](const io::LayerMark& ref) {
        const auto& [layer, mark] = ref;
        return Pick{HwmRef{.layer = layers[layer.value()],
                           .mark = static_cast<std::uint32_t>(mark)}};
      }};
  const auto& [camera, range, selected, window, compare, picked_datum] = view;
  return {.camera = from_file(camera),
          .range = range.value_or(default_range),
          .selected = selected.transform(
              [&](const auto& of) { return std::visit(selected_of, of); }),
          .window = window,
          .compare = compare.transform(
              [](const io::CompareLook& look) { return from_file(look); }),
          .picked_datum = picked_datum};
}

// ---- Answers ----------------------------------------------------------------

[[nodiscard]] io::AnsweredStation to_file(const AnsweredChoice& choice) {
  return std::visit(
      core::Overloaded{
          [](const CoopsAnswer& c) -> io::AnsweredStation {
            const auto& [station, wish] = c;
            return io::CoopsAnswer{.id = station, .pick = pick_of(wish)};
          },
          [](const UsgsAnswer& c) -> io::AnsweredStation {
            const auto& [station, series, site] = c;
            return io::UsgsAnswer{
                .id = station, .series = series, .site = site.series()};
          },
          [](const NdbcChoice& c) -> io::AnsweredStation {
            return buoy_of(c);
          }},
      choice);
}
[[nodiscard]] AnsweredChoice from_file(const io::AnsweredStation& station) {
  return std::visit(
      core::Overloaded{
          [](const io::CoopsAnswer& s) -> AnsweredChoice {
            const auto& [id, pick] = s;
            return CoopsAnswer{.station = id, .wish = wish_of(pick)};
          },
          [](const io::UsgsAnswer& s) -> AnsweredChoice {
            const auto& [id, series, site] = s;
            return UsgsAnswer{.station = id,
                              .series = series,
                              .site = core::usgs::SiteSeries{site}};
          },
          [](const io::NdbcStation& s) -> AnsweredChoice {
            return buoy_from(s);
          }},
      station);
}

[[nodiscard]] io::SessionAnswer to_file(const KeptAnswer& answer) {
  const auto& [range, choice, fetched, name, location, inputs] =
      answer->parts();
  const auto series_of = [&answer](const SeriesInput& input) {
    // The rest is of a file's series, or of a plain gauge's, which no session
    // holds: the others have the usual ones.
    const auto& [series, role, note, origin, digits, surface] = input;
    return io::AnswerSeries{
        .role = to_file(role),
        // The series, kept by its answer.
        .series = core::Shared<core::TimeSeries>::of(
                      {answer.pointer(), std::addressof(series)})
                      .value()};
  };
  return {.range = range,
          .station = to_file(choice),
          .fetched = fetched,
          .name = name,
          .location = location,
          .series = core::to_vector(inputs | std::views::transform(series_of))};
}
/// nullopt when this version does not know the column that was asked for: it
/// would give the answer to another question.
[[nodiscard]] std::optional<KeptAnswer> from_file(
    const io::SessionAnswer& answer) {
  const auto& [range, station, fetched, name, location, series] = answer;
  if (const auto* const buoy = std::get_if<io::NdbcStation>(&station);
      buoy != nullptr and loses_column(*buoy)) {
    return std::nullopt;
  }
  return KeptAnswer{SavedAnswer{SavedAnswerParts{
      .range = range,
      .choice = from_file(station),
      .fetched = fetched,
      .name = name,
      .location = location,
      .inputs = core::to_vector(
          series | std::views::transform([](const io::AnswerSeries& s) {
            const auto& [role, of] = s;
            return SeriesInput{.series = *of,
                               .role = from_file(role),
                               .surface = std::nullopt};
          }))}}};
}

/// That the menu lacks a column that is chosen of a buoy, wherever the file has
/// it: once for each buoy.
[[nodiscard]] std::vector<io::Warning> lost_columns(
    const io::SessionFile& file) {
  std::vector<std::string> buoys;
  const auto look_at = core::Overloaded{[&buoys](const io::NdbcStation& buoy) {
                                          if (loses_column(buoy)) {
                                            buoys.emplace_back(buoy.id.value());
                                          }
                                        },
                                        [](const auto&) {}};
  const auto look_at_pick = [&look_at](const io::StationPick& pick) {
    std::visit(look_at, pick);
  };
  if (file.view.selected) {
    std::visit(core::Overloaded{look_at_pick, [](const io::LayerMark&) {}},
               *file.view.selected);
  }
  if (file.work.compare) {
    std::ranges::for_each(file.work.compare->members, [&](const auto& member) {
      if (member) {
        look_at_pick(member->station);
      }
    });
  }
  std::ranges::for_each(file.answers, [&look_at](const auto& answer) {
    std::visit(look_at, answer.station);
  });
  std::ranges::sort(buoys);
  const auto same = std::ranges::unique(buoys);
  buoys.erase(same.begin(), same.end());
  return core::to_vector(
      std::move(buoys) | std::views::transform([](const std::string& buoy) {
        return io::Warning{.code = io::WarningCode::newer_content_ignored,
                           .subject = buoy};
      }));
}

}  // namespace

bool is_worth_keeping(const SessionWork& work) noexcept {
  return not work.layers.empty() or work.compare.has_value();
}

LayerWork work_of(const LayerState& layer) {
  using Settings = std::variant<StationSettings, MarksSettings>;
  const auto& [id, name, source, shown, content] = layer;
  return {.id = id,
          .name = name,
          .source = source,
          .shown = shown,
          .settings = std::visit(
              [](const auto& of) -> Settings { return of.set; }, content)};
}

SessionWork work_of(const SessionState& state) {
  const auto& [layers, types, pairing, compare, look, answers] = state;
  return {.layers = core::to_vector(
              layers | std::views::transform([](const LayerState& layer) {
                return work_of(layer);
              })),
          .types = types,
          .pairing = pairing,
          .compare = compare};
}

io::SessionFile to_file(const SessionState& state,
                        const SessionImprint& imprint) {
  const auto& [layers, types, pairing, compare, look, answers] = state;
  const auto& [application, saved, display] = imprint;
  const Places places{layers};
  auto compared = compare.and_then(
      [&places](const CompareWork& c) { return to_file(c, places); });
  io::SessionView view = to_file(look, places, compared);
  return {
      .application = application,
      .saved = saved,
      .display = display,
      .work = {.layers = core::to_vector(
                   layers | std::views::transform([](const LayerState& layer) {
                     return to_file(layer);
                   })),
               .types = types,
               .pairing = to_file(pairing, places),
               .compare = std::move(compared)},
      .view = std::move(view),
      .answers = core::to_vector(
          answers | std::views::transform([](const KeptAnswer& answer) {
            return to_file(answer);
          }))};
}

std::expected<io::SessionShare, io::FormatError> share_of(
    const LayerState& layer) {
  return io::session_share(to_file(layer));
}

io::Read<SessionState> from_file(const io::SessionFile& file, LayerIds fresh) {
  const auto& [layers, types, pairing, compare] = file.work;
  std::vector<io::Warning> warnings = core::filter_map(layers, lost_color);
  const bool no_run = compare and compares_no_run(*compare, layers);
  if (no_run) {
    warnings.push_back({.code = io::WarningCode::session_measure_replaced});
  }
  std::ranges::move(lost_columns(file), std::back_inserter(warnings));
  return {
      .value = {.layers = core::to_vector(
                    std::views::zip(layers, fresh) |
                    std::views::transform([](const auto& layer) {
                      return from_file(std::get<0>(layer), std::get<1>(layer));
                    })),
                .types = types,
                .pairing = from_file(pairing, fresh),
                .compare = compare.transform([&](const io::SessionCompare& c) {
                  CompareWork work = from_file(c, fresh);
                  work.measure =
                      no_run ? Measure{SeriesMeasure::observed} : work.measure;
                  return work;
                }),
                .look = from_file(file.view, fresh),
                .answers =
                    core::filter_map(file.answers,
                                     [](const io::SessionAnswer& answer) {
                                       return from_file(answer);
                                     })},
      .warnings = std::move(warnings)};
}

}  // namespace mov::view
