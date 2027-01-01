// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Writing a session (docs/session-format.md): one line after the other, each
// whole in memory and then gzipped into the file.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "axis_pool.hpp"
#include "json_blocks.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/atomic_file.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/session_header.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/gzip.hpp"
#include "mov/io/session.hpp"
#include "mov/io/text_file.hpp"
#include "session_text.hpp"

namespace mov::io {

namespace {

namespace jt = detail::json_text;
namespace limits = session_limits;
namespace words = detail::session;
using core::LengthUnit;
using detail::Members;

// ---- values --------------------------------------------------------------

// The shortest text that reads back as the same double. A JSON reader takes
// "-0" for the integer 0, so that the sign needs the point.
void append_number(std::string& out, double value) {
  if (value == 0.0 and std::signbit(value)) {
    out += "-0.0";
  } else {
    jt::append_shortest(out, value);
  }
}

void append_count(std::string& out, std::size_t n) { out += std::to_string(n); }

void append_ms(std::string& out, std::chrono::milliseconds ms) {
  out += std::to_string(ms.count());
}

void append_time(std::string& out, core::Time t) {
  append_ms(out, t.time_since_epoch());
}

void append_bool(std::string& out, bool b) { out += b ? "true" : "false"; }

void append_meters(std::string& out, core::Length length) {
  append_number(out, length.as(LengthUnit::meter));
}

// `[a,b,…]`, each item written by `emit(out, item)`.
template <std::ranges::input_range R, class Emit>
void append_array(std::string& out, R&& items, Emit emit) {
  out.push_back('[');
  core::append_joined(out, std::forward<R>(items), ",", std::move(emit));
  out.push_back(']');
}

void append_bounds(std::string& out, const core::TimeRange& range) {
  Members m{out};
  append_time(m.member("from"), range.begin());
  append_time(m.member("to"), range.end());
  m.close();
}

void append_range(std::string& out, const core::QueryRange& range) {
  std::visit(core::Overloaded{[&out](const core::Latest& latest) {
                                Members m{out};
                                append_ms(m.member("latest_ms"),
                                          latest.span.duration());
                                m.close();
                              },
                              [&out](const core::Between& between) {
                                append_bounds(out, between.range);
                              }},
             range);
}

void append_position(Members& m, const core::Location& at) {
  append_number(m.member("lon"), at.lon());
  append_number(m.member("lat"), at.lat());
}

// Takes the text of a line so far, at each item of its long lists: it can
// count it and throw it away, since nothing looks back at it.
using AfterItem = std::function<void(std::string&)>;
// Leaves the line whole.
void whole_line(std::string& /*line*/) {}

// `quantity`, and what the file says of a column. A quantity that is not in
// the registry can have a standard name of its own.
void append_meta(Members& m, const core::SeriesMeta& meta) {
  jt::append_string(m.member("quantity"), core::token(meta.quantity()));
  if (const auto* const generic =
          std::get_if<core::GenericQuantity>(&meta.quantity());
      generic != nullptr and not generic->standard_name().empty()) {
    jt::append_string(m.member("standard_name"), generic->standard_name());
  }
  if (not meta.label().empty()) {
    jt::append_string(m.member("label"), meta.label());
  }
  if (const auto& unit = meta.unit()) {
    jt::append_string(m.member("unit"), core::udunits(*unit));
  }
  if (const auto datum = meta.datum()) {
    jt::append_string(m.member("datum"), core::to_string(*datum));
  }
}

// ---- stations ------------------------------------------------------------

template <core::Provider P>
void append_id(Members& m, const core::StationId<P>& id) {
  jt::append_string(m.member("network"), core::to_token(P::source));
  jt::append_string(m.member("id"), id.value());
}

void append_place(Members& m, const LayerStation& place) {
  append_count(m.member("layer"), place.layer.value());
  append_count(m.member("station"), place.station.value());
}

void append_datum_by(Members& m, DatumPickedBy by) {
  jt::append_string(m.member("datum_by"),
                    words::token_of(words::datum_by_tokens, by));
}

struct PickMembers {
  Members& m;

  void operator()(const CoopsPick& pick) const {
    const words::ProductText product = words::text_of(pick.product);
    jt::append_string(m.member("product"), product.product);
    if (product.interval) {
      jt::append_string(m.member("interval"), *product.interval);
    }
    jt::append_string(m.member("datum"),
                      detail::catalog::datum_token(pick.datum));
    append_datum_by(m, pick.datum_by);
  }
  void operator()(const CoopsStation& s) const {
    append_id(m, s.id);
    if (s.pick) {
      operator()(*s.pick);
    }
  }
  void operator()(const CoopsAnswer& s) const {
    append_id(m, s.id);
    operator()(s.pick);
  }
  void operator()(const core::usgs::ByParameter& series) const {
    jt::append_string(m.member("parameter"), series.parameter.view());
    if (series.sublocation) {
      jt::append_string(m.member("sublocation"), series.sublocation->view());
    }
  }
  void operator()(const UsgsStation& s) const {
    append_id(m, s.id);
    if (not s.pick) {
      return;
    }
    operator()(s.pick->series);
    if (s.pick->datum_by != DatumPickedBy::by_default) {
      append_datum_by(m, s.pick->datum_by);
    }
  }
  void operator()(const UsgsAnswer& s) const {
    append_id(m, s.id);
    operator()(s.series);
  }
  void operator()(const NdbcStation& s) const {
    append_id(m, s.id);
    if (s.column) {
      jt::append_string(m.member("column"), core::token(*s.column));
    }
  }
  void operator()(const LayerStation& place) const { append_place(m, place); }
};

template <class Pick>
void append_pick(std::string& out, const Pick& station) {
  Members m{out};
  std::visit(PickMembers{m}, station);
  m.close();
}

void append_station(std::string& out, const SessionStation& station) {
  Members m{out};
  std::visit(
      core::Overloaded{
          [&m](const LayerStation& place) { append_place(m, place); },
          [&m]<class P>(const core::StationId<P>& id) { append_id(m, id); }},
      station);
  m.close();
}

// ---- layers --------------------------------------------------------------

void append_color(std::string& out, const SessionColor& color) {
  Members m{out};
  std::visit(
      core::Overloaded{
          [&m](PaletteColor c) { append_count(m.member("slot"), c.slot); },
          [&m](RgbColor c) {
            append_array(m.member("rgb"), std::array{c.red, c.green, c.blue},
                         [](std::string& o, std::uint8_t part) {
                           append_count(o, part);
                         });
          }},
      color);
  m.close();
}

void append_stated(std::string& out, const core::ColumnStatement& stated) {
  Members m{out};
  if (stated.quantity) {
    jt::append_string(m.member("quantity"), core::token(*stated.quantity));
  }
  if (stated.unit) {
    jt::append_string(m.member("unit"), core::udunits(*stated.unit));
  }
  if (stated.datum) {
    jt::append_string(m.member("datum"), core::to_string(*stated.datum));
  }
  m.close();
}

struct ShiftMembers {
  Members& m;

  void operator()(const core::Raise& s) const {
    append_meters(m.member("raise_m"), s.by);
  }
  void operator()(const core::Rebase& s) const {
    append_meters(m.member("rebase_m"), s.by);
    jt::append_string(m.member("from"), core::to_string(s.from));
    jt::append_string(m.member("onto"), core::to_string(s.onto));
  }
  void operator()(const core::PlainOffset& s) const {
    append_number(m.member("add"), s.by);
  }
};

void append_column(std::string& out, const core::SeriesMeta& meta,
                   const core::ColumnSettings& column) {
  Members m{out};
  append_meta(m, meta);
  if (column.stated != core::ColumnStatement{}) {
    append_stated(m.member("stated"), column.stated);
  }
  if (column.shift) {
    Members shift{m.member("shift")};
    std::visit(ShiftMembers{shift}, *column.shift);
    shift.close();
  }
  m.close();
}

void append_file_station(std::string& out, const core::FileStation& station) {
  Members m{out};
  jt::append_string(m.member("id"), station.id.view());
  jt::append_string(m.member("name"), station.name.view());
  append_position(m, station.location);
  if (station.native) {
    Members native{m.member("native")};
    append_number(native.member("x"), station.native->x());
    append_number(native.member("y"), station.native->y());
    append_count(native.member("epsg"),
                 static_cast<std::size_t>(station.native->crs().code()));
    native.close();
  }
  if (station.source) {
    jt::append_string(m.member("network"), core::to_token(*station.source));
  }
  m.close();
}

void append_stations(std::string& out, const SessionStations& layer,
                     const AfterItem& done) {
  const core::StationTable& table = *layer.table;
  Members m{out};
  if (layer.kind) {
    jt::append_string(m.member("kind"), to_token(*layer.kind));
  }
  jt::append_string(m.member("role"),
                    words::token_of(words::role_tokens, layer.role));
  append_color(m.member("color"), layer.color);
  if (layer.line != LineStyle::solid) {
    jt::append_string(m.member("line"),
                      words::token_of(words::line_tokens, layer.line));
  }
  append_ms(m.member("time_shift_ms"), layer.settings.later());
  append_array(m.member("columns"),
               std::views::zip(table.schema(), layer.settings.columns()),
               [](std::string& o, const auto& column) {
                 append_column(o, std::get<0>(column), std::get<1>(column));
               });
  append_array(m.member("station"), table.stations(),
               [&](std::string& o, core::StationIndex i) {
                 append_file_station(o, table.station(i));
                 done(o);
               });
  m.close();
}

void append_marks(std::string& out, const SessionMarks& layer) {
  Members m{out};
  jt::append_string(m.member("unit"),
                    words::token_of(words::mark_unit_tokens, layer.unit));
  append_array(m.member("breaks_m"), layer.classes.breaks(), append_meters);
  Members plot{m.member("plot")};
  jt::append_string(plot.member("intercept"),
                    words::token_of(words::intercept_tokens, layer.intercept));
  std::string& band = plot.member("band");
  if (layer.band) {
    append_count(band, static_cast<std::size_t>(*layer.band));
  } else {
    band += "null";
  }
  plot.close();
  m.close();
}

void append_layer(std::string& out, const SessionLayer& layer,
                  const AfterItem& done) {
  Members m{out};
  jt::append_string(m.member("name"), layer.name.view());
  jt::append_string(m.member("source"), layer.source.view());
  append_bool(m.member("shown"), layer.shown);
  std::visit(core::Overloaded{[&](const SessionStations& data) {
                                append_stations(m.member("stations"), data,
                                                done);
                              },
                              [&m](const SessionMarks& data) {
                                append_marks(m.member("marks"), data);
                              }},
             layer.data);
  m.close();
}

// ---- line 2 --------------------------------------------------------------

void append_pairing(std::string& out, const SessionPairing& pairing,
                    const AfterItem& done) {
  Members m{out};
  if (pairing.tolerance) {
    append_count(m.member("tolerance_m"),
                 static_cast<std::size_t>(*pairing.tolerance));
  }
  append_array(m.member("manual"), pairing.manual,
               [&done](std::string& o, const auto& pair) {
                 const auto& [station, partner] = pair;
                 Members row{o};
                 append_place(row, station);
                 std::string& with = row.member("with");
                 if (partner) {
                   append_station(with, *partner);
                 } else {
                   with += "null";
                 }
                 row.close();
                 done(o);
               });
  if (not pairing.against_tide.empty()) {
    append_array(m.member("against_tide"), pairing.against_tide,
                 [&done](std::string& o, LayerIndex run) {
                   append_count(o, run.value());
                   done(o);
                 });
  }
  m.close();
}

void append_measure(std::string& out, const SessionMeasure& measure) {
  Members m{out};
  const auto of_layer = [&m](std::string_view token, LayerIndex layer) {
    jt::append_string(m.member("of"), token);
    append_count(m.member("layer"), layer.value());
  };
  std::visit(
      core::Overloaded{
          [&m](SeriesMeasure of) {
            jt::append_string(m.member("of"),
                              words::token_of(words::measure_tokens, of));
          },
          [&](ModelMeasure of) { of_layer(words::model_token, of.layer); },
          [&](ModelMinusObserved of) {
            of_layer(words::model_minus_observed_token, of.layer);
          }},
      measure);
  m.close();
}

void append_compare(std::string& out, const SessionCompare& compare) {
  Members m{out};
  append_range(m.member("range"), compare.range);
  append_measure(m.member("measure"), compare.measure);
  const auto places = std::views::iota(std::size_t{0}, SessionCompare::slots);
  append_array(m.member("members"),
               places | std::views::filter([&compare](std::size_t slot) {
                 return compare.members.at(slot).has_value();
               }),
               [&compare](std::string& o, std::size_t slot) {
                 const auto& member = compare.members.at(slot);
                 Members row{o};
                 append_count(row.member("slot"), slot);
                 append_bool(row.member("shown"), member->shown);
                 append_pick(row.member("station"), member->station);
                 row.close();
               });
  m.close();
}

void append_work(std::string& out, const SessionWork& work,
                 const AfterItem& done) {
  Members m{out};
  append_array(m.member("layers"), work.layers,
               [&done](std::string& o, const SessionLayer& layer) {
                 append_layer(o, layer, done);
               });
  Members types{m.member("types")};
  for (const auto& [type, shown] : work.types) {
    append_bool(types.member(type), shown);
  }
  types.close();
  append_pairing(m.member("pairing"), work.pairing, done);
  if (work.compare) {
    append_compare(m.member("compare"), *work.compare);
  }
  m.close();
}

void append_look(std::string& out, const CompareLook& look) {
  Members m{out};
  if (look.at) {
    append_bounds(m.member("at"), *look.at);
  }
  if (look.highlighted) {
    append_count(m.member("highlighted"), *look.highlighted);
  }
  append_bool(m.member("comparing"), look.comparing);
  m.close();
}

void append_view(std::string& out, const SessionView& view) {
  Members m{out};
  Members camera{m.member("camera")};
  append_number(camera.member("lat"), view.camera.center.lat());
  append_number(camera.member("lon"), view.camera.center.lon());
  append_number(camera.member("zoom"), view.camera.zoom);
  camera.close();
  if (view.range) {
    append_range(m.member("range"), *view.range);
  }
  if (view.selected) {
    std::string& selected = m.member("selected");
    std::visit(core::Overloaded{[&selected](const StationPick& station) {
                                  append_pick(selected, station);
                                },
                                [&selected](const LayerMark& mark) {
                                  Members row{selected};
                                  append_count(row.member("layer"),
                                               mark.layer.value());
                                  append_count(row.member("mark"), mark.mark);
                                  row.close();
                                }},
               *view.selected);
  }
  if (view.window) {
    append_bounds(m.member("window"), *view.window);
  }
  if (view.compare) {
    append_look(m.member("compare"), *view.compare);
  }
  if (view.picked_datum) {
    jt::append_string(m.member("picked_datum"),
                      detail::catalog::datum_token(*view.picked_datum));
  }
  m.close();
}

void append_header(std::string& out, const SessionFile& session,
                   const AfterItem& done) {
  Members m{out};
  jt::append_string(m.member("application"), session.application.view());
  jt::append_timestamp(m.member("saved"), session.saved);
  Members display{m.member("display")};
  if (const auto units = session.display.units) {
    jt::append_string(display.member("units"),
                      words::token_of(words::unit_tokens, *units));
  }
  jt::append_string(display.member("zone"), session.display.zone.view());
  display.close();
  append_work(m.member("work"), session.work, done);
  append_view(m.member("view"), session.view);
  append_count(m.member("answers"), session.answers.size());
  m.close();
}

// ---- the other lines -----------------------------------------------------

void append_answer(std::string& out, const SessionAnswer& answer) {
  Members line{out};
  Members m{line.member("answer")};
  append_range(m.member("range"), answer.range.range());
  append_pick(m.member("station"), answer.station);
  append_bounds(m.member("at"), answer.range.at());
  append_time(m.member("fetched"), answer.fetched);
  jt::append_string(m.member("name"), answer.name.view());
  append_position(m, answer.location);
  if (const auto* const usgs = std::get_if<UsgsAnswer>(&answer.station)) {
    detail::append_usgs_series(m.member("site"), usgs->site);
  }
  append_array(m.member("columns"), answer.series,
               [](std::string& o, const AnswerSeries& s) {
                 Members column{o};
                 jt::append_string(
                     column.member("role"),
                     words::token_of(words::answer_role_tokens, s.role));
                 append_meta(column, s.series->meta());
                 column.close();
               });
  m.close();
  line.close();
}

void append_axis(std::string& out, std::span<const core::Time> times) {
  Members line{out};
  std::string& runs = line.member("axis");
  runs.push_back('[');
  bool first = true;
  words::for_each_run(times, [&](const words::AxisRun& run) {
    runs += std::exchange(first, false) ? "[" : ",[";
    append_time(runs, run.start);
    runs.push_back(',');
    append_ms(runs, run.step);
    runs.push_back(',');
    append_count(runs, run.count);
    runs.push_back(']');
  });
  runs.push_back(']');
  line.close();
}

// `[[first,count],…]`: which of the missing samples are dry.
void append_dry(std::string& out, std::span<const core::Sample> samples) {
  out.push_back('[');
  bool is_first = true;
  words::for_each_dry_run(samples, [&](std::size_t first, std::size_t count) {
    out += std::exchange(is_first, false) ? "[" : ",[";
    append_count(out, first);
    out.push_back(',');
    append_count(out, count);
    out.push_back(']');
  });
  out.push_back(']');
}

// `append_owner(m)` names whose series it is.
template <class AppendOwner>
void append_series(std::string& out, AppendOwner append_owner, std::size_t axis,
                   std::span<const core::Sample> samples) {
  Members line{out};
  Members m{line.member("series")};
  append_owner(m);
  append_count(m.member("axis"), axis);
  append_array(m.member("value"), samples,
               [](std::string& o, const core::Sample& s) {
                 if (const auto value = s.value()) {
                   append_number(o, *value);
                 } else {
                   o += "null";
                 }
               });
  if (std::ranges::any_of(samples, &core::Sample::is_dry)) {
    append_dry(m.member("dry"), samples);
  }
  m.close();
  line.close();
}

void append_mark_line(std::string& out, LayerIndex layer,
                      std::span<const core::HighWaterMark> marks) {
  Members line{out};
  Members m{line.member("marks")};
  append_count(m.member("layer"), layer.value());
  append_array(
      m.member("mark"), marks,
      [](std::string& o, const core::HighWaterMark& mark) {
        o.push_back('[');
        append_number(o, mark.location.lon());
        o.push_back(',');
        append_number(o, mark.location.lat());
        o.push_back(',');
        append_meters(o, mark.ground);
        o.push_back(',');
        append_meters(o, mark.observed);
        o.push_back(',');
        if (const auto* const wet = std::get_if<core::Wet>(&mark.modeled)) {
          append_meters(o, wet->elevation);
        } else {
          o += "null";
        }
        o.push_back(']');
      });
  m.close();
  line.close();
}

// ---- the file ------------------------------------------------------------

// Hands each line over once it is whole, until the sink has enough.
class LineWriter {
 public:
  // Takes a line with its line end; false to stop.
  using Sink = std::function<bool(std::string_view)>;

  explicit LineWriter(Sink sink) : sink_{std::move(sink)} {}

  // The line that `append(out)` writes, unless the sink has said stop.
  template <class Append>
  void line(Append append) {
    if (stopped_) {
      return;
    }
    line_.clear();
    append(line_);
    line_.push_back('\n');
    stopped_ = not sink_(line_);
  }

 private:
  Sink sink_;
  std::string line_;
  bool stopped_ = false;
};

void append_first_line(std::string& out, const SessionFile& session) {
  Members m{out};
  jt::append_string(m.member("format"), detail::session_format);
  jt::append_string(m.member("version"), std::format("{}.{}", session_major,
                                                     words::minor_of(session)));
  m.member("requires") += "[]";
  m.close();
}

// The different axes of the whole session, and the number of each series'.
struct Axes {
  detail::AxisPool pool;
  // By layer (none for one of marks) and axis of its table, and by answer and
  // series.
  std::vector<std::vector<std::size_t>> of_layers;
  std::vector<std::vector<std::size_t>> of_answers;
};

[[nodiscard]] Axes axes_of(const SessionFile& session) {
  Axes axes;
  const auto numbers = [&pool = axes.pool](const auto& all) {
    return core::to_vector(
        all | std::views::transform([&pool](std::span<const core::Time> times) {
          return pool.add(times).index;
        }));
  };
  axes.of_layers = core::to_vector(
      session.work.layers | std::views::transform([&](const SessionLayer& l) {
        const auto* const data = std::get_if<SessionStations>(&l.data);
        return data != nullptr ? numbers(data->table->axes())
                               : std::vector<std::size_t>{};
      }));
  axes.of_answers = core::to_vector(
      session.answers | std::views::transform([&](const SessionAnswer& a) {
        return numbers(a.series |
                       std::views::transform([](const AnswerSeries& s) {
                         return s.series->times();
                       }));
      }));
  return axes;
}

[[nodiscard]] auto indices(const std::ranges::sized_range auto& items) {
  return std::views::iota(std::size_t{0}, std::ranges::size(items));
}

// The data lines of layer `l`.
void write_layer(LineWriter& to, LayerIndex l, const SessionLayer& layer,
                 std::span<const std::size_t> axes) {
  if (const auto* const marks = std::get_if<SessionMarks>(&layer.data)) {
    to.line([&](std::string& out) { append_mark_line(out, l, *marks->marks); });
    return;
  }
  const core::StationTable& table =
      *std::get<SessionStations>(layer.data).table;
  // Loops with a word: a line for each column of each station, in this order.
  for (const core::StationIndex i : table.stations()) {
    for (const std::size_t k : indices(table.schema())) {
      to.line([&](std::string& out) {
        append_series(
            out,
            [&](Members& m) {
              append_place(m, {.layer = l, .station = i});
              append_count(m.member("column"), k);
            },
            axes[table.axis_of(i)], table.column(i, core::ColumnIndex{k}));
      });
    }
  }
}

void write_answer_series(LineWriter& to, std::size_t a,
                         const SessionAnswer& answer,
                         std::span<const std::size_t> axes) {
  for (const std::size_t k : indices(answer.series)) {
    to.line([&](std::string& out) {
      append_series(
          out,
          [&](Members& m) {
            append_count(m.member("answer"), a);
            append_count(m.member("column"), k);
          },
          axes[k], answer.series[k].series->samples());
    });
  }
}

// Every line, in the format's order, until the sink stops.
// Precondition: check_session(session), which has seen to the limits.
void write_lines(LineWriter& to, const SessionFile& session) {
  const auto& layers = session.work.layers;
  const auto& answers = session.answers;
  to.line([&](std::string& out) { append_first_line(out, session); });
  to.line([&](std::string& out) { append_header(out, session, whole_line); });
  // Loops with a word: each line is written when its turn comes.
  for (const SessionAnswer& answer : answers) {
    to.line([&](std::string& out) { append_answer(out, answer); });
  }
  const Axes axes = axes_of(session);
  for (const std::span<const core::Time> times : axes.pool.axes()) {
    to.line([&](std::string& out) { append_axis(out, times); });
  }
  for (const std::size_t l : indices(layers)) {
    write_layer(to, LayerIndex{l}, layers[l], axes.of_layers[l]);
  }
  for (const std::size_t a : indices(answers)) {
    write_answer_series(to, a, answers[a], axes.of_answers[a]);
  }
}

}  // namespace

std::uint64_t detail::session::layer_size(const SessionLayer& layer) {
  std::uint64_t size = 1;  // the comma
  std::string text;
  const auto count = [&size](std::string& piece) {
    size += piece.size();
    piece.clear();
  };
  append_layer(text, layer, count);
  count(text);
  return size;
}

std::uint64_t detail::session::header_line_size(const SessionFile& session) {
  std::uint64_t size = 1;  // the line end
  std::string text;
  const auto count = [&size](std::string& piece) {
    size += piece.size();
    piece.clear();
  };
  append_header(text, session, count);
  count(text);
  return size;
}

std::uint64_t detail::session::answer_line_size(const SessionAnswer& answer) {
  std::string text;
  append_answer(text, answer);
  return std::uint64_t{text.size()} + 1;
}

std::expected<std::string, FormatError> format_session(
    const SessionFile& session) {
  return check_session(session).transform([&session] {
    std::string text;
    LineWriter to{[&text](std::string_view line) {
      text += line;
      return true;
    }};
    write_lines(to, session);
    return text;
  });
}

std::expected<void, Error> write_session(const std::filesystem::path& path,
                                         const SessionFile& session,
                                         const StopToken& stop) {
  if (auto ok = check_session(session); not ok) {
    return detail::fail(std::move(ok).error());
  }
  return write_file_atomic(
      path,
      [&](std::ostream& out) -> std::expected<void, Error> {
        detail::ChunkSink file{out, stop};
        GzipSink packed{
            [&file](std::string_view chunk) { return file.write(chunk); }};
        // An empty chunk: only the stop is asked.
        LineWriter to{[&](std::string_view line) {
          return file.write("") and packed.write(line);
        }};
        write_lines(to, session);
        static_cast<void>(packed.finish());
        return file.body_result();
      },
      stop);
}

}  // namespace mov::io
