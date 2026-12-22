// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/io/csv_export.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/civil_time.hpp"
#include "mov/io/text_file.hpp"

namespace mov::io {

namespace {

constexpr std::string_view header_row{
    "station_id,station_name,time_utc,quantity,value,status,unit,datum\r\n"};
// Daily values (decision 34): a day is not an instant, so its column is
// `date`; the statistic and the sublocation follow the datum.
constexpr std::string_view daily_header_row{
    "station_id,station_name,date,quantity,value,status,unit,datum,statistic,"
    "sublocation\r\n"};
constexpr std::size_t chunk_bytes = std::size_t{1} << 16;

// The characters a spreadsheet takes as the start of a formula (OWASP).
constexpr bool starts_formula(char c) {
  return c == '=' or c == '+' or c == '-' or c == '@' or c == '\t' or c == '\r';
}

// RFC 4180 quoting (a semicolon too: it separates fields in the locales that
// write a decimal comma), with the formula guard in front of the text.
void append_text_cell(std::string& out, std::string_view text) {
  const bool guard = not text.empty() and starts_formula(text.front());
  const bool quote = text.find_first_of(",;\"\r\n") != std::string_view::npos;
  if (quote) {
    out += '"';
  }
  if (guard) {
    out += '\'';
  }
  for (const char c : text) {
    if (c == '"' and quote) {
      out += '"';
    }
    out += c;
  }
  if (quote) {
    out += '"';
  }
}

std::string text_cell(std::string_view text) {
  std::string out;
  append_text_cell(out, text);
  return out;
}

void append_time(std::string& out, core::Time t) {
  const detail::CivilTime c = detail::civil_fields(t);
  std::format_to(std::back_inserter(out),
                 "{}{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z",
                 c.year < 0 ? "-" : "", c.year < 0 ? -c.year : c.year, c.month,
                 c.day, c.hour, c.minute, c.second, c.millisecond);
}

// YYYY-MM-DD, years as append_time's.
void append_date(std::string& out, std::chrono::local_days day) {
  const detail::CivilDate c =
      detail::civil_from_days(day.time_since_epoch().count());
  std::format_to(std::back_inserter(out), "{}{:04}-{:02}-{:02}",
                 c.year < 0 ? "-" : "", c.year < 0 ? -c.year : c.year, c.month,
                 c.day);
}

void append_sample(std::string& out, const core::Sample& sample) {
  const std::optional<double> value = sample.value();
  if (value) {
    std::format_to(std::back_inserter(out), "{:.6f},value", *value);
  } else {
    out += sample.is_dry() ? ",dry" : ",missing";
  }
}

// The text around the time and the sample of one (station, column) pair: the
// cells that do not change from row to row.
struct RowFrame {
  std::string before_time;  // id,name,
  std::string after_time;   // ,quantity,
  std::string after_value;  // ,unit,datum[,statistic,sublocation] CRLF
};

// `extra` holds the cells after the datum, each with its leading comma.
RowFrame frame_of(const core::FileStation& station,
                  const core::SeriesMeta& meta, std::string_view extra = {}) {
  RowFrame frame;
  append_text_cell(frame.before_time, station.id.view());
  frame.before_time += ',';
  append_text_cell(frame.before_time, station.name.view());
  frame.before_time += ',';
  frame.after_time = ',' + text_cell(core::token(meta.quantity())) + ',';
  frame.after_value = ',';
  const std::optional<core::Unit>& unit = meta.unit();
  if (unit) {
    append_text_cell(frame.after_value, core::symbol(*unit));
  }
  frame.after_value += ',';
  const std::optional<core::VerticalDatum> datum = meta.datum();
  if (datum) {
    append_text_cell(frame.after_value, core::to_string(*datum));
  }
  frame.after_value += extra;
  frame.after_value += "\r\n";
  return frame;
}

// The CSV text, built in `buffer` and handed to `flush` whenever it holds at
// least `chunk` bytes, and at the end. flush takes the text out of the buffer
// (clearing it) and returns false to stop, as a failed stream does.
template <class Flush>
struct Sink {
  std::string buffer;
  std::size_t chunk{};
  Flush flush;

  /// After a row: false when flush stopped the export.
  bool row_done() { return buffer.size() < chunk or flush(buffer); }
};

// One row per position of `axis` (times or days) with its sample, framed by
// `frame`; false when the sink stopped the export.
template <class Axis, class AppendAxis, class Flush>
bool emit_rows(Sink<Flush>& sink, const RowFrame& frame, const Axis& axis,
               std::span<const core::Sample> samples, AppendAxis append_axis) {
  assert(samples.size() == axis.size());  // a series is as long as its axis
  for (const auto& [at, sample] : std::views::zip(axis, samples)) {
    sink.buffer += frame.before_time;
    append_axis(sink.buffer, at);
    sink.buffer += frame.after_time;
    append_sample(sink.buffer, sample);
    sink.buffer += frame.after_value;
    if (not sink.row_done()) {
      return false;
    }
  }
  return true;
}

// One table's rows: station by station, then column, then time; false when
// the sink stopped the export.
template <class Flush>
bool emit_table(Sink<Flush>& sink, const core::StationTable& table) {
  for (const core::StationIndex i : table.stations()) {
    const std::span<const core::Time> times = table.times(i);
    for (const std::size_t k :
         std::views::iota(std::size_t{0}, table.schema().size())) {
      const RowFrame frame = frame_of(table.station(i), table.schema()[k]);
      if (not emit_rows(sink, frame, times,
                        table.column(i, core::ColumnIndex{k}), append_time)) {
        return false;
      }
    }
  }
  return true;
}

#ifndef NDEBUG
// format_csv's precondition over several tables: no two (station id,
// quantity token, unit, datum) row keys are equal, as the cells read back.
// Within one table they cannot be (ids and tokens are unique there).
bool row_keys_distinct(std::span<const core::StationTable> tables) {
  using Key = std::tuple<std::string_view, std::string_view, std::string_view,
                         std::optional<core::VerticalDatum>>;
  std::vector<Key> keys;
  for (const core::StationTable& table : tables) {
    for (const core::StationIndex i : table.stations()) {
      for (const core::SeriesMeta& meta : table.schema()) {
        const std::optional<core::Unit>& unit = meta.unit();
        keys.emplace_back(
            table.station(i).id.view(), core::token(meta.quantity()),
            unit ? core::symbol(*unit) : std::string_view{}, meta.datum());
      }
    }
  }
  std::ranges::sort(keys);
  return std::ranges::adjacent_find(keys) == keys.end();
}
#endif

// The header, then each table's rows in order.
template <class Flush>
void emit_csv(std::span<const core::StationTable> tables, std::size_t chunk,
              Flush flush) {
  assert(row_keys_distinct(tables));  // see format_csv(span)
  Sink<Flush> sink{.buffer = std::string{header_row},
                   .chunk = chunk,
                   .flush = std::move(flush)};
  for (const core::StationTable& table : tables) {
    if (not emit_table(sink, table)) {
      return;
    }
  }
  sink.flush(sink.buffer);
}

// The daily CSV, as emit_csv: element by element, then day.
template <class Flush>
void emit_daily_csv(std::span<const DailyAtStation> stations, std::size_t chunk,
                    Flush flush) {
  Sink<Flush> sink{.buffer = std::string{daily_header_row},
                   .chunk = chunk,
                   .flush = std::move(flush)};
  for (const DailyAtStation& s : stations) {
    const core::usgs::StatisticId statistic = s.data.statistic();
    std::string extra{','};
    extra += statistic.view();
    extra += ',';
    if (s.sublocation) {
      append_text_cell(extra, s.sublocation->view());
    }
    const RowFrame frame = frame_of(s.station, s.data.meta(), extra);
    if (not emit_rows(sink, frame, s.data.days(), s.data.samples(),
                      append_date)) {
      return;
    }
  }
  sink.flush(sink.buffer);
}

// The whole text of an emitter in one chunk: the buffer is the result.
template <class Emit>
std::string format_with(const Emit& emit) {
  std::string out;
  emit(std::numeric_limits<std::size_t>::max(), [&out](std::string& buffer) {
    out = std::move(buffer);
    buffer.clear();
    return true;
  });
  return out;
}

// An emitter's text, written atomically in 64 KiB chunks; `stop` is checked
// before each chunk and before the rename.
template <class Emit>
std::expected<void, Error> write_with(const std::filesystem::path& path,
                                      const Emit& emit, const StopToken& stop) {
  return write_file_atomic(
      path,
      [&emit, &stop](std::ostream& out) {
        detail::ChunkSink sink{out, stop};
        emit(chunk_bytes,
             [&sink](std::string& buffer) { return sink(buffer); });
        return sink.body_result();
      },
      stop);
}

}  // namespace

std::string format_csv(std::span<const core::StationTable> tables) {
  return format_with([tables](std::size_t chunk, auto flush) {
    emit_csv(tables, chunk, flush);
  });
}

std::string format_csv(const core::StationTable& table) {
  return format_csv(std::span{&table, 1});
}

std::expected<void, Error> write_csv(const std::filesystem::path& path,
                                     std::span<const core::StationTable> tables,
                                     const StopToken& stop) {
  return write_with(
      path,
      [tables](std::size_t chunk, auto flush) {
        emit_csv(tables, chunk, flush);
      },
      stop);
}

std::expected<void, Error> write_csv(const std::filesystem::path& path,
                                     const core::StationTable& table,
                                     const StopToken& stop) {
  return write_csv(path, std::span{&table, 1}, stop);
}

std::string format_csv(std::span<const DailyAtStation> stations) {
  return format_with([stations](std::size_t chunk, auto flush) {
    emit_daily_csv(stations, chunk, flush);
  });
}

std::expected<void, Error> write_csv(const std::filesystem::path& path,
                                     std::span<const DailyAtStation> stations,
                                     const StopToken& stop) {
  return write_with(
      path,
      [stations](std::size_t chunk, auto flush) {
        emit_daily_csv(stations, chunk, flush);
      },
      stop);
}

}  // namespace mov::io
