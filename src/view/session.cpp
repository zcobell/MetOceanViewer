// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/session.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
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

[[nodiscard]] io::SeriesMeasure to_file(Measure measure) {
  switch (measure) {
    case Measure::observed:
      return io::SeriesMeasure::observed;
    case Measure::predicted:
      return io::SeriesMeasure::predicted;
    case Measure::residual:
      return io::SeriesMeasure::residual;
  }
  std::unreachable();
}
[[nodiscard]] Measure from_file(io::SeriesMeasure measure) {
  switch (measure) {
    case io::SeriesMeasure::observed:
      return Measure::observed;
    case io::SeriesMeasure::predicted:
      return Measure::predicted;
    case io::SeriesMeasure::residual:
      return Measure::residual;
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
            return PaletteSlot::make(saved.slot).transform(
                [](PaletteSlot slot) { return LayerColor{slot}; });
          },
          [](io::RgbColor saved) {
            return std::optional{LayerColor{OwnColor{.red = saved.red,
                                                     .green = saved.green,
                                                     .blue = saved.blue}}};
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

/// The layers of a state by their place, to name them in a file.
class Places {
 public:
  explicit Places(std::span<const LayerWork> layers) : layers_{layers} {}

  [[nodiscard]] std::optional<io::LayerIndex> layer(LayerId id) const {
    const auto found = std::ranges::find(layers_, id, &LayerWork::id);
    return found != layers_.end()
               ? std::optional{io::LayerIndex{static_cast<std::size_t>(
                     found - layers_.begin())}}
               : std::nullopt;
  }
  /// The layer `id` of stations that is a run.
  [[nodiscard]] std::optional<io::LayerIndex> run(LayerId id) const {
    return layer(id).and_then([this](io::LayerIndex at) {
      const auto* const stations =
          std::get_if<StationSettings>(&layers_[at.value()].settings);
      return stations != nullptr and stations->role == LayerRole::model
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
  std::span<const LayerWork> layers_;
};

/// nullopt for a station of a layer that is gone.
[[nodiscard]] std::optional<io::StationPick> to_file(const SavedChoice& choice,
                                                     const Places& places) {
  using Pick = std::optional<io::StationPick>;
  return std::visit(
      core::Overloaded{
          [](const SavedCoops& s) -> Pick {
            return io::CoopsStation{
                .id = s.station,
                .pick = s.wish.transform([](const CoopsWish& wish) {
                  return io::CoopsPick{.product = wish.product,
                                       .datum = wish.datum,
                                       .datum_by = to_file(wish.datum_by)};
                })};
          },
          [](const SavedUsgs& s) -> Pick {
            return io::UsgsStation{
                .id = s.station,
                .pick = s.series.transform(
                    [&s](const core::usgs::ByParameter& series) {
                      return io::UsgsPick{
                          .series = series,
                          .datum_by = s.datum_by == DatumBy::by_default
                                          ? std::nullopt
                                          : std::optional{to_file(s.datum_by)}};
                    })};
          },
          [](const NdbcChoice& s) -> Pick {
            return io::NdbcStation{
                .id = s.station,
                .column = s.column.transform(
                    [](NdbcColumn column) { return quantity_of(column); })};
          },
          [&places](const ProjectStation& s) -> Pick {
            return places.station(s.ref);
          }},
      choice);
}

/// The menu's column of a quantity, which a file can have of any.
[[nodiscard]] std::optional<NdbcColumn> column_of(core::Quantity quantity) {
  return row_of(ndbc_column_menu, quantity, &NdbcColumnRow::quantity)
      .transform([](std::size_t row) { return ndbc_column_menu[row].column; });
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
            return SavedCoops{
                .station = s.id,
                .wish = s.pick.transform([](const io::CoopsPick& picked) {
                  return CoopsWish{.product = picked.product,
                                   .datum = picked.datum,
                                   .datum_by = from_file(picked.datum_by)};
                })};
          },
          [](const io::UsgsStation& s) -> SavedChoice {
            if (not s.pick) {
              return SavedUsgs{.station = s.id, .series = std::nullopt};
            }
            return SavedUsgs{
                .station = s.id,
                .series = s.pick->series,
                .datum_by =
                    s.pick->datum_by
                        .transform([](io::DatumPickedBy by) {
                          return from_file(by);
                        })
                        .value_or(DatumBy::by_default)};
          },
          [](const io::NdbcStation& s) -> SavedChoice {
            return NdbcChoice{.station = s.id,
                              .column = s.column.and_then(column_of)};
          },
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

/// Precondition: `data` is the layer's.
[[nodiscard]] io::SessionLayer to_file(const LayerWork& layer,
                                       const LayerData& data) {
  using Out = std::variant<io::SessionStations, io::SessionMarks>;
  return {
      .name = text_of(layer.name),
      .source = file_name_of(layer.source),
      .shown = layer.shown,
      .data = std::visit(
          core::Overloaded{
              [](const StationSettings& set, const StationsData& of) -> Out {
                return io::SessionStations{.kind = of.kind,
                                           .role = to_file(set.role),
                                           .color = to_file(set.color),
                                           .line = to_file(set.line),
                                           .settings = set.series,
                                           .table = of.table};
              },
              [](const MarksSettings& set,
                 const core::Shared<HwmContent>& content) -> Out {
                using Marks = std::vector<core::HighWaterMark>;
                return io::SessionMarks{
                    .unit = content->unit,
                    .classes = set.classes,
                    .intercept = set.plot.intercept,
                    .band = set.plot.band,
                    // The vector, kept by its content.
                    .marks = core::Shared<Marks>::of(
                                 {content.pointer(),
                                  std::addressof(content->marks)})
                                 .value()};
              },
              [](const auto&, const auto&) -> Out { std::unreachable(); }},
          layer.settings, data)};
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

[[nodiscard]] LayerWork from_file(const io::SessionLayer& layer, LayerId id) {
  using Settings = std::variant<StationSettings, MarksSettings>;
  return {.id = id,
          .name = std::string{layer.name.view()},
          .source = std::string{layer.source.view()},
          .shown = layer.shown,
          .settings = std::visit(
              core::Overloaded{
                  [](const io::SessionStations& s) -> Settings {
                    return StationSettings{
                        .role = from_file(s.role),
                        .color = from_file(s.color).value_or(
                            next_palette_slot({})),
                        .line = line_style_of(s.line),
                        .series = s.settings};
                  },
                  [](const io::SessionMarks& m) -> Settings {
                    return MarksSettings{
                        .classes = m.classes,
                        .plot = {.intercept = m.intercept, .band = m.band}};
                  }},
              layer.data)};
}
[[nodiscard]] LayerData data_from_file(const io::SessionLayer& layer) {
  return std::visit(
      core::Overloaded{[](const io::SessionStations& s) -> LayerData {
                         return StationsData{.kind = s.kind, .table = s.table};
                       },
                       [&layer](const io::SessionMarks& m) -> LayerData {
                         return core::Shared{HwmContent{
                             .file = std::string{layer.source.view()},
                             .marks = *m.marks,
                             .unit = m.unit}};
                       }},
      layer.data);
}

[[nodiscard]] io::SessionPairing to_file(const PairingWork& pairing,
                                         const Places& places) {
  io::SessionPairing out{.tolerance = pairing.tolerance};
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
  const std::vector<Row> rows =
      core::filter_map(pairing.manual, row_of_pair);
  out.manual.insert(rows.begin(), rows.end());
  const std::vector<io::LayerIndex> runs = core::filter_map(
      pairing.against_tide,
      [&places](LayerId run) { return places.run(run); });
  out.against_tide.insert(runs.begin(), runs.end());
  return out;
}

[[nodiscard]] PairingWork from_file(const io::SessionPairing& pairing,
                                    std::span<const LayerId> layers) {
  PairingWork out{.tolerance = pairing.tolerance};
  const auto station_of = [layers](const io::SessionStation& station) {
    return std::visit(
        core::Overloaded{[layers](const io::LayerStation& s) -> StationRef {
                           return from_file(s, layers);
                         },
                         []<core::Provider P>(const core::StationId<P>& id)
                             -> StationRef { return CatalogRef<P>{.id = id}; }},
        station);
  };
  std::ranges::transform(
      pairing.manual, std::inserter(out.manual, out.manual.end()),
      [&](const auto& pair) {
        return ManualPairs::value_type{from_file(pair.first, layers),
                                       pair.second.transform(station_of)};
      });
  std::ranges::transform(
      pairing.against_tide,
      std::inserter(out.against_tide, out.against_tide.end()),
      [layers](io::LayerIndex run) { return layers[run.value()]; });
  return out;
}

/// That Compare drew a run, which this version does not; nullopt when it drew
/// one of its measures.
[[nodiscard]] std::optional<io::Warning> lost_measure(
    const io::SessionCompare& compare) {
  return std::holds_alternative<io::SeriesMeasure>(compare.measure)
             ? std::nullopt
             : std::optional{io::Warning{
                   .code = io::WarningCode::session_measure_replaced}};
}

/// nullopt without a station.
[[nodiscard]] std::optional<io::SessionCompare> to_file(
    const CompareWork& compare, const std::optional<core::TimeRange>& at,
    const Places& places) {
  io::SessionCompare out{.range = compare.range,
                         .measure = to_file(compare.measure)};
  if (at) {
    if (const auto resolved = core::ResolvedRange::make(compare.range, *at)) {
      out.range = *resolved;
    }
  }
  std::ranges::transform(
      compare.members, out.members.begin(),
      [&places](const std::optional<ComparedWork>& member) {
        return member.and_then([&places](const ComparedWork& m) {
          return to_file(m.choice, places)
              .transform([&m](const io::StationPick& pick) {
                return io::ComparedStation{.station = pick, .shown = m.shown};
              });
        });
      });
  const bool any = std::ranges::any_of(
      out.members, [](const auto& member) { return member.has_value(); });
  return any ? std::optional{std::move(out)} : std::nullopt;
}

[[nodiscard]] CompareWork from_file(const io::SessionCompare& compare,
                                    std::span<const LayerId> layers) {
  const auto* const measure = std::get_if<io::SeriesMeasure>(&compare.measure);
  CompareWork out{.range = io::query_range(compare.range),
                  .measure = measure != nullptr ? from_file(*measure)
                                                : Measure::observed};
  std::ranges::transform(
      compare.members, out.members.begin(),
      [layers](const std::optional<io::ComparedStation>& member) {
        return member.transform([layers](const io::ComparedStation& m) {
          return ComparedWork{.choice = from_file(m.station, layers),
                              .shown = m.shown};
        });
      });
  return out;
}

// ---- The look ---------------------------------------------------------------

[[nodiscard]] io::SessionView to_file(const SessionLook& look,
                                      const Places& places,
                                      const std::optional<io::SessionCompare>&
                                          compare) {
  using Selected = std::variant<io::StationPick, io::LayerMark>;
  const auto selected_of = core::Overloaded{
      [&places](const SavedChoice& station) {
        return to_file(station, places)
            .transform([](const io::StationPick& pick) {
              return Selected{pick};
            });
      },
      [&places](const HwmRef& mark) {
        return places.layer(mark.layer)
            .transform([&mark](io::LayerIndex layer) {
              return Selected{io::LayerMark{.layer = layer, .mark = mark.mark}};
            });
      }};
  return {.camera = {.center = look.camera.center(),
                     .zoom = look.camera.zoom_level()},
          .range = look.range,
          .selected = look.selected.and_then([&](const auto& selected) {
            return std::visit(selected_of, selected);
          }),
          .window = look.window,
          .highlighted = look.highlighted.and_then(
              [&compare](CompareSlot slot) {
                return compare and compare->members.at(slot.index())
                           ? std::optional{slot.index()}
                           : std::nullopt;
              }),
          .picked_datum = look.picked_datum,
          .comparing = look.comparing};
}

/// A zoom that no map has is the nearest that one has.
[[nodiscard]] CameraPosition from_file(const io::SessionCamera& camera) {
  return CameraPosition::make(
             {.lat = camera.center.lat(), .lon = camera.center.lon()},
             std::clamp(camera.zoom, 0.0, CameraPosition::max_zoom_level))
      .value_or(home_camera());
}

[[nodiscard]] SessionLook look_from_file(const io::SessionFile& file,
                                         std::span<const LayerId> layers) {
  const io::SessionView& view = file.view;
  using Selected = std::variant<SavedChoice, HwmRef>;
  const auto selected_of = core::Overloaded{
      [layers](const io::StationPick& pick) {
        return Selected{from_file(pick, layers)};
      },
      [layers](const io::LayerMark& mark) {
        return Selected{
            HwmRef{.layer = layers[mark.layer.value()],
                   .mark = static_cast<std::uint32_t>(mark.mark)}};
      }};
  const auto* const resolved =
      file.work.compare
          ? std::get_if<core::ResolvedRange>(&file.work.compare->range)
          : nullptr;
  return {.camera = from_file(view.camera),
          .range = view.range.value_or(default_range),
          .selected = view.selected.transform([&](const auto& selected) {
            return std::visit(selected_of, selected);
          }),
          .window = view.window,
          .compared_at = resolved != nullptr
                             ? std::optional{resolved->at()}
                             : std::nullopt,
          .highlighted = view.highlighted.and_then(&CompareSlot::make),
          .picked_datum = view.picked_datum,
          .comparing = view.comparing};
}

// ---- Answers ----------------------------------------------------------------

[[nodiscard]] io::AnsweredStation to_file(const AnsweredChoice& choice) {
  return std::visit(
      core::Overloaded{
          [](const CoopsAnswer& c) -> io::AnsweredStation {
            return io::CoopsAnswer{
                .id = c.station,
                .pick = {.product = c.wish.product,
                         .datum = c.wish.datum,
                         .datum_by = to_file(c.wish.datum_by)}};
          },
          [](const UsgsAnswer& c) -> io::AnsweredStation {
            return io::UsgsAnswer{
                .id = c.station, .series = c.series, .site = c.site.series()};
          },
          [](const NdbcChoice& c) -> io::AnsweredStation {
            return io::NdbcStation{
                .id = c.station,
                .column = c.column.transform(
                    [](NdbcColumn column) { return quantity_of(column); })};
          }},
      choice);
}
[[nodiscard]] AnsweredChoice from_file(const io::AnsweredStation& station) {
  return std::visit(
      core::Overloaded{
          [](const io::CoopsAnswer& s) -> AnsweredChoice {
            return CoopsAnswer{.station = s.id,
                               .wish = {.product = s.pick.product,
                                        .datum = s.pick.datum,
                                        .datum_by = from_file(s.pick.datum_by)}};
          },
          [](const io::UsgsAnswer& s) -> AnsweredChoice {
            return UsgsAnswer{.station = s.id,
                              .series = s.series,
                              .site = core::usgs::SiteSeries{s.site}};
          },
          [](const io::NdbcStation& s) -> AnsweredChoice {
            return NdbcChoice{.station = s.id,
                              .column = s.column.and_then(column_of)};
          }},
      station);
}

[[nodiscard]] io::SessionAnswer to_file(
    const std::shared_ptr<const SavedAnswer>& answer) {
  const SavedAnswerParts& parts = answer->parts();
  const auto series_of = [&answer](const SeriesInput& input) {
    return io::AnswerSeries{
        .role = to_file(input.role),
        // The series, kept by its answer.
        .series = core::Shared<core::TimeSeries>::of(
                      {answer, std::addressof(input.series)})
                      .value()};
  };
  return {.range = parts.range,
          .station = to_file(parts.choice),
          .fetched = parts.fetched,
          .name = parts.name,
          .location = parts.location,
          .series = core::to_vector(parts.inputs |
                                    std::views::transform(series_of))};
}
[[nodiscard]] std::shared_ptr<const SavedAnswer> from_file(
    const io::SessionAnswer& answer) {
  return std::make_shared<const SavedAnswer>(SavedAnswerParts{
      .range = answer.range,
      .choice = from_file(answer.station),
      .fetched = answer.fetched,
      .name = answer.name,
      .location = answer.location,
      .inputs = core::to_vector(
          answer.series | std::views::transform([](const io::AnswerSeries& s) {
            return SeriesInput{.series = *s.series, .role = from_file(s.role)};
          }))});
}

// ---- Ranges that nobody chose -----------------------------------------------

[[nodiscard]] std::chrono::milliseconds length_of(
    const core::QueryRange& range) {
  return std::visit(
      core::Overloaded{
          [](const core::Latest& latest) { return latest.span.duration(); },
          [](const core::Between& between) {
            return between.range.end() - between.range.begin();
          }},
      range);
}

/// Whether `range` may be asked for because a file says so: a network answered
/// it, or it is no longer than one that a user would ask for without a thought.
[[nodiscard]] bool may_be_asked(const core::QueryRange& range,
                                std::span<const io::SessionAnswer> answers) {
  return length_of(range) <= max_unanswered_range or
         std::ranges::contains(answers, range, [](const auto& answer) {
           return answer.range.range();
         });
}

/// `range`, or the usual one in place of what may not be asked, told in
/// `warnings` as of `where`.
[[nodiscard]] core::QueryRange checked_range(
    const core::QueryRange& range, std::span<const io::SessionAnswer> answers,
    std::string_view where, std::vector<io::Warning>& warnings) {
  if (may_be_asked(range, answers)) {
    return range;
  }
  warnings.push_back({.code = io::WarningCode::session_range_replaced,
                      .subject = std::string{where}});
  return default_range;
}

}  // namespace

bool is_worth_keeping(const SessionWork& work) noexcept {
  return not work.layers.empty() or work.compare.has_value();
}

bool operator==(const SessionState& a, const SessionState& b) {
  return a.work == b.work and a.data == b.data and a.look == b.look and
         std::ranges::equal(a.answers, b.answers,
                            [](const auto& x, const auto& y) {
                              return x == y or *x == *y;
                            });
}

io::SessionFile to_file(const SessionState& state,
                        const SessionImprint& imprint) {
  assert(state.data.size() == state.work.layers.size());
  const Places places{state.work.layers};
  auto compare = state.work.compare.and_then([&](const CompareWork& c) {
    return to_file(c, state.look.compared_at, places);
  });
  io::SessionView look = to_file(state.look, places, compare);
  return {.application = imprint.application,
          .saved = imprint.saved,
          .display = imprint.display,
          .work = {.layers = core::to_vector(
                       std::views::zip(state.work.layers, state.data) |
                       std::views::transform([](const auto& layer) {
                         return to_file(std::get<0>(layer),
                                        std::get<1>(layer));
                       })),
                   .types = state.work.types,
                   .pairing = to_file(state.work.pairing, places),
                   .compare = std::move(compare)},
          .view = std::move(look),
          .answers = core::to_vector(
              state.answers |
              std::views::transform(
                  [](const std::shared_ptr<const SavedAnswer>& answer) {
                    return to_file(answer);
                  }))};
}

io::Read<SessionState> from_file(const io::SessionFile& file,
                                 std::span<const LayerId> fresh) {
  assert(file.work.layers.size() <= fresh.size());
  std::vector<io::Warning> warnings =
      core::filter_map(file.work.layers, lost_color);
  if (auto measure = file.work.compare.and_then(lost_measure)) {
    warnings.push_back(*std::move(measure));
  }
  SessionState state{
      .work = {.layers = core::to_vector(
                   std::views::zip(file.work.layers, fresh) |
                   std::views::transform([](const auto& layer) {
                     return from_file(std::get<0>(layer), std::get<1>(layer));
                   })),
               .types = file.work.types,
               .pairing = from_file(file.work.pairing, fresh),
               .compare = file.work.compare.transform(
                   [&](const io::SessionCompare& compare) {
                     return from_file(compare, fresh);
                   })},
      .data = core::to_vector(file.work.layers |
                              std::views::transform(&data_from_file)),
      .look = look_from_file(file, fresh),
      .answers = core::to_vector(
          file.answers | std::views::transform(
                             [](const io::SessionAnswer& answer) {
                               return from_file(answer);
                             }))};
  state.look.range =
      checked_range(state.look.range, file.answers, "view", warnings);
  if (state.work.compare) {
    core::QueryRange& range = state.work.compare->range;
    range = checked_range(range, file.answers, "compare", warnings);
  }
  return {.value = std::move(state), .warnings = std::move(warnings)};
}

}  // namespace mov::view
