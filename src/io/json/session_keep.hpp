// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is kept of each line of a session. Every array has its limit here, so
// that it is cut off while it is parsed. Private to src/io/json/.

#pragma once

#include <array>
#include <cstddef>
#include <tuple>

#include "decode.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/session.hpp"

namespace mov::io::detail::session {

namespace limits = session_limits;
using json::Field;
using json::Keep;
using json::leaf;

// ---- what is kept
// ------------------------------------------------------------
//
// Every array has its limit here, so that it is cut off while it is parsed.

inline constexpr std::size_t max_features = 64;
inline constexpr std::size_t numbers_of_run = 3;  // start, step, count
inline constexpr std::size_t numbers_of_dry = 2;  // first, count
inline constexpr std::size_t numbers_of_mark =
    5;  // lon, lat, ground, observed, model
inline constexpr std::size_t breaks =
    std::tuple_size_v<core::ErrorClasses::Breaks>;

template <std::size_t N>
[[nodiscard]] constexpr Keep object(const std::array<Field, N>& fields) {
  return Keep{.fields = fields, .unknown_names = true};
}

inline constexpr Keep features_keep{.element = &leaf,
                                    .max_elements = max_features};
inline constexpr std::array first_fields{
    Field{.name = "format", .keep = &leaf},
    Field{.name = "version", .keep = &leaf},
    Field{.name = "requires", .keep = &features_keep}};
inline constexpr Keep first_keep = object(first_fields);

inline constexpr std::array range_fields{
    Field{.name = "latest_ms", .keep = &leaf},
    Field{.name = "from", .keep = &leaf}, Field{.name = "to", .keep = &leaf}};
inline constexpr Keep range_keep = object(range_fields);
inline constexpr std::array bounds_fields{Field{.name = "from", .keep = &leaf},
                                          Field{.name = "to", .keep = &leaf}};
inline constexpr Keep bounds_keep = object(bounds_fields);

// A station of a network or of a layer, with what is asked of it. A mark is
// selected in the same place.
inline constexpr std::array pick_fields{
    Field{.name = "network", .keep = &leaf},
    Field{.name = "id", .keep = &leaf},
    Field{.name = "product", .keep = &leaf},
    Field{.name = "interval", .keep = &leaf},
    Field{.name = "datum", .keep = &leaf},
    Field{.name = "datum_by", .keep = &leaf},
    Field{.name = "parameter", .keep = &leaf},
    Field{.name = "sublocation", .keep = &leaf},
    Field{.name = "column", .keep = &leaf},
    Field{.name = "layer", .keep = &leaf},
    Field{.name = "station", .keep = &leaf},
    Field{.name = "mark", .keep = &leaf}};
inline constexpr Keep pick_keep = object(pick_fields);

inline constexpr std::array display_fields{
    Field{.name = "units", .keep = &leaf},
    Field{.name = "zone", .keep = &leaf}};
inline constexpr Keep display_keep = object(display_fields);

inline constexpr Keep rgb_keep{.element = &leaf, .max_elements = 3};
inline constexpr std::array color_fields{
    Field{.name = "slot", .keep = &leaf},
    Field{.name = "rgb", .keep = &rgb_keep}};
inline constexpr Keep color_keep = object(color_fields);
inline constexpr std::array stated_fields{
    Field{.name = "quantity", .keep = &leaf},
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "datum", .keep = &leaf}};
inline constexpr Keep stated_keep = object(stated_fields);
inline constexpr std::array shift_fields{
    Field{.name = "raise_m", .keep = &leaf},
    Field{.name = "rebase_m", .keep = &leaf},
    Field{.name = "from", .keep = &leaf}, Field{.name = "onto", .keep = &leaf},
    Field{.name = "add", .keep = &leaf}};
inline constexpr Keep shift_keep = object(shift_fields);
inline constexpr std::array column_fields{
    Field{.name = "quantity", .keep = &leaf},
    Field{.name = "standard_name", .keep = &leaf},
    Field{.name = "label", .keep = &leaf},
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "datum", .keep = &leaf},
    Field{.name = "stated", .keep = &stated_keep},
    Field{.name = "shift", .keep = &shift_keep}};
inline constexpr Keep column_keep = object(column_fields);
inline constexpr Keep columns_keep{.element = &column_keep,
                                   .max_elements = limits::columns};
inline constexpr std::array native_fields{Field{.name = "x", .keep = &leaf},
                                          Field{.name = "y", .keep = &leaf},
                                          Field{.name = "epsg", .keep = &leaf}};
inline constexpr Keep native_keep = object(native_fields);
inline constexpr std::array station_fields{
    Field{.name = "id", .keep = &leaf},
    Field{.name = "name", .keep = &leaf},
    Field{.name = "lon", .keep = &leaf},
    Field{.name = "lat", .keep = &leaf},
    Field{.name = "native", .keep = &native_keep},
    Field{.name = "network", .keep = &leaf}};
inline constexpr Keep station_keep = object(station_fields);
inline constexpr Keep station_list_keep{.element = &station_keep,
                                        .max_elements = limits::stations};
inline constexpr std::array stations_fields{
    Field{.name = "kind", .keep = &leaf},
    Field{.name = "role", .keep = &leaf},
    Field{.name = "color", .keep = &color_keep},
    Field{.name = "line", .keep = &leaf},
    Field{.name = "time_shift_ms", .keep = &leaf},
    Field{.name = "columns", .keep = &columns_keep},
    Field{.name = "station", .keep = &station_list_keep}};
inline constexpr Keep stations_keep = object(stations_fields);

inline constexpr Keep breaks_keep{.element = &leaf, .max_elements = breaks};
inline constexpr std::array plot_fields{
    Field{.name = "intercept", .keep = &leaf},
    Field{.name = "band", .keep = &leaf}};
inline constexpr Keep plot_keep = object(plot_fields);
inline constexpr std::array marks_fields{
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "breaks_m", .keep = &breaks_keep},
    Field{.name = "plot", .keep = &plot_keep}};
inline constexpr Keep marks_keep = object(marks_fields);

inline constexpr std::array layer_fields{
    Field{.name = "name", .keep = &leaf},
    Field{.name = "source", .keep = &leaf},
    Field{.name = "shown", .keep = &leaf},
    Field{.name = "stations", .keep = &stations_keep},
    Field{.name = "marks", .keep = &marks_keep}};
inline constexpr Keep layer_keep = object(layer_fields);
inline constexpr Keep layers_keep{.element = &layer_keep,
                                  .max_elements = limits::layers};

// The types are named by their tokens: none is unknown.
inline constexpr Keep types_keep{.unknown_names = true,
                                 .max_unknown = limits::shown_types};
inline constexpr std::array pair_fields{
    Field{.name = "layer", .keep = &leaf},
    Field{.name = "station", .keep = &leaf},
    Field{.name = "with", .keep = &pick_keep}};
inline constexpr Keep pair_keep = object(pair_fields);
inline constexpr Keep pairs_keep{.element = &pair_keep,
                                 .max_elements = limits::manual_pairs};
inline constexpr Keep runs_keep{.element = &leaf,
                                .max_elements = limits::layers};
inline constexpr std::array pairing_fields{
    Field{.name = "tolerance_m", .keep = &leaf},
    Field{.name = "manual", .keep = &pairs_keep},
    Field{.name = "against_tide", .keep = &runs_keep}};
inline constexpr Keep pairing_keep = object(pairing_fields);
inline constexpr std::array measure_fields{
    Field{.name = "of", .keep = &leaf}, Field{.name = "layer", .keep = &leaf}};
inline constexpr Keep measure_keep = object(measure_fields);
inline constexpr std::array member_fields{
    Field{.name = "slot", .keep = &leaf}, Field{.name = "shown", .keep = &leaf},
    Field{.name = "station", .keep = &pick_keep}};
inline constexpr Keep member_keep = object(member_fields);
inline constexpr Keep members_keep{.element = &member_keep,
                                   .max_elements = SessionCompare::slots};
inline constexpr std::array compare_fields{
    Field{.name = "range", .keep = &range_keep},
    Field{.name = "measure", .keep = &measure_keep},
    Field{.name = "members", .keep = &members_keep}};
inline constexpr Keep compare_keep = object(compare_fields);
inline constexpr std::array work_fields{
    Field{.name = "layers", .keep = &layers_keep},
    Field{.name = "types", .keep = &types_keep},
    Field{.name = "pairing", .keep = &pairing_keep},
    Field{.name = "compare", .keep = &compare_keep}};
inline constexpr Keep work_keep = object(work_fields);

inline constexpr std::array camera_fields{Field{.name = "lat", .keep = &leaf},
                                          Field{.name = "lon", .keep = &leaf},
                                          Field{.name = "zoom", .keep = &leaf}};
inline constexpr Keep camera_keep = object(camera_fields);
inline constexpr std::array look_fields{
    Field{.name = "at", .keep = &bounds_keep},
    Field{.name = "highlighted", .keep = &leaf},
    Field{.name = "comparing", .keep = &leaf}};
inline constexpr Keep look_keep = object(look_fields);
inline constexpr std::array view_fields{
    Field{.name = "camera", .keep = &camera_keep},
    Field{.name = "range", .keep = &range_keep},
    Field{.name = "selected", .keep = &pick_keep},
    Field{.name = "window", .keep = &bounds_keep},
    Field{.name = "compare", .keep = &look_keep},
    Field{.name = "picked_datum", .keep = &leaf}};
inline constexpr Keep view_keep = object(view_fields);

inline constexpr std::array header_fields{
    Field{.name = "application", .keep = &leaf},
    Field{.name = "saved", .keep = &leaf},
    Field{.name = "display", .keep = &display_keep},
    Field{.name = "work", .keep = &work_keep},
    Field{.name = "view", .keep = &view_keep},
    Field{.name = "answers", .keep = &leaf}};
inline constexpr Keep header_keep = object(header_fields);

inline constexpr Keep site_keep{.element = &json::usgs_series_keep,
                                .max_elements = limits::site_series};
inline constexpr std::array answer_column_fields{
    Field{.name = "role", .keep = &leaf},
    Field{.name = "quantity", .keep = &leaf},
    Field{.name = "standard_name", .keep = &leaf},
    Field{.name = "label", .keep = &leaf},
    Field{.name = "unit", .keep = &leaf},
    Field{.name = "datum", .keep = &leaf}};
inline constexpr Keep answer_column_keep = object(answer_column_fields);
inline constexpr Keep answer_columns_keep{.element = &answer_column_keep,
                                          .max_elements = limits::columns};
inline constexpr std::array answer_fields{
    Field{.name = "range", .keep = &range_keep},
    Field{.name = "station", .keep = &pick_keep},
    Field{.name = "at", .keep = &bounds_keep},
    Field{.name = "fetched", .keep = &leaf},
    Field{.name = "name", .keep = &leaf},
    Field{.name = "lon", .keep = &leaf},
    Field{.name = "lat", .keep = &leaf},
    Field{.name = "site", .keep = &site_keep},
    Field{.name = "columns", .keep = &answer_columns_keep}};
inline constexpr Keep answer_keep = object(answer_fields);

inline constexpr Keep run_keep{.element = &leaf,
                               .max_elements = numbers_of_run};
inline constexpr Keep axis_keep{.element = &run_keep,
                                .max_elements = limits::axis_runs};
inline constexpr Keep values_keep{.element = &leaf,
                                  .max_elements = limits::values};
inline constexpr Keep dry_run_keep{.element = &leaf,
                                   .max_elements = numbers_of_dry};
inline constexpr Keep dry_keep{.element = &dry_run_keep,
                               .max_elements = limits::values};
inline constexpr std::array series_fields{
    Field{.name = "layer", .keep = &leaf},
    Field{.name = "station", .keep = &leaf},
    Field{.name = "answer", .keep = &leaf},
    Field{.name = "column", .keep = &leaf},
    Field{.name = "axis", .keep = &leaf},
    Field{.name = "value", .keep = &values_keep},
    Field{.name = "dry", .keep = &dry_keep}};
inline constexpr Keep series_keep = object(series_fields);
inline constexpr Keep mark_keep{.element = &leaf,
                                .max_elements = numbers_of_mark};
inline constexpr Keep mark_list_keep{.element = &mark_keep,
                                     .max_elements = limits::marks};
inline constexpr std::array mark_line_fields{
    Field{.name = "layer", .keep = &leaf},
    Field{.name = "mark", .keep = &mark_list_keep}};
inline constexpr Keep mark_line_keep = object(mark_line_fields);
inline constexpr std::array line_fields{
    Field{.name = "answer", .keep = &answer_keep},
    Field{.name = "axis", .keep = &axis_keep},
    Field{.name = "series", .keep = &series_keep},
    Field{.name = "marks", .keep = &mark_line_keep}};
inline constexpr Keep line_keep = object(line_fields);

}  // namespace mov::io::detail::session
