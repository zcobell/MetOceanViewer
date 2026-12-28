// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The lines of a session as values (docs/session-format.md), one line at a
// time: what belongs together across lines is session_read.cpp's. Private to
// src/io/json/.

#pragma once

#include <chrono>
#include <compare>
#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::session {

// ---- line 2 --------------------------------------------------------------

/// A layer or a station by its place in the file, where those that are left out
/// count too.
enum class LayerInFile : std::size_t {};
struct StationInFile {
  LayerInFile layer;
  core::StationIndex station;
  friend constexpr auto operator<=>(const StationInFile&,
                                    const StationInFile&) = default;
};

/// The data lines that a layer has further down: one for each column of each
/// station, or one of marks. None that this version knows, for a kind of layer
/// that it does not.
struct SeriesLines {
  std::size_t stations;
  std::size_t columns;
};
struct MarkLine {};
struct UnknownLines {};
using LayerLines = std::variant<SeriesLines, MarkLine, UnknownLines>;

/// A column of a layer: as the file had it, and its settings.
struct ColumnDraft {
  core::SeriesMeta meta;
  SessionColumn settings;
};

/// A layer without its data.
struct StationsDraft {
  std::optional<FileType> kind;
  SessionRole role;
  SessionColor color;
  std::chrono::milliseconds time_shift;
  std::vector<ColumnDraft> columns;
  std::vector<core::FileStation> stations;
};
struct MarksDraft {
  MarkUnit unit;
  core::ErrorClasses classes;
  core::Intercept intercept;
  std::optional<MarkBand> band;
};
struct LayerDraft {
  core::StationText name;
  core::StationText source;
  bool shown;
  std::variant<StationsDraft, MarksDraft> data;
};

/// A layer of the file: its data lines, and what it is; nullopt for one that is
/// left out.
struct LayerPart {
  LayerLines lines;
  std::optional<LayerDraft> layer;
};

/// Line 2. What refers to a layer names its place among the layers that are
/// not left out. A selected mark is not checked: its layer's marks come later.
struct HeaderDraft {
  core::StationText application;
  std::chrono::sys_seconds saved;
  SessionDisplay display;
  std::vector<LayerPart> layers;
  std::map<std::string, bool, std::less<>> types;
  SessionPairing pairing;
  std::optional<SessionCompare> compare;
  SessionView view;
  /// How many `answer` lines follow.
  std::size_t answers;
};

// ---- the other lines -----------------------------------------------------

/// A series of an answer, without its data.
struct AnswerColumn {
  AnswerRole role;
  core::SeriesMeta meta;
};
/// An answer without its series.
struct AnswerDraft {
  /// `series` is empty.
  SessionAnswer answer;
  std::vector<AnswerColumn> columns;
};
/// An answer of the file: how many series it has further down, and what it is;
/// nullopt for one that is left out.
struct AnswerPart {
  std::size_t series;
  std::optional<AnswerDraft> answer;
};

/// Whose data a line has, by the places in the file.
enum class AnswerInFile : std::size_t {};
struct ColumnOfLayer {
  LayerInFile layer;
  core::StationIndex station;
  core::ColumnIndex column;
  friend bool operator==(const ColumnOfLayer&, const ColumnOfLayer&) = default;
};
struct ColumnOfAnswer {
  AnswerInFile answer;
  core::ColumnIndex column;
  friend bool operator==(const ColumnOfAnswer&,
                         const ColumnOfAnswer&) = default;
};
struct MarksOfLayer {
  LayerInFile layer;
  friend bool operator==(const MarksOfLayer&, const MarksOfLayer&) = default;
};
using DataOwner = std::variant<ColumnOfLayer, ColumnOfAnswer, MarksOfLayer>;

struct SeriesLine {
  std::size_t axis;
  std::vector<core::Sample> samples;
};
struct DataLine {
  DataOwner owner;
  std::variant<SeriesLine, std::vector<core::HighWaterMark>> data;
};

/// A line that has nothing this version knows.
struct UnknownLine {};

using OtherLine =
    std::variant<UnknownLine, AnswerPart, core::TimeAxis, DataLine>;

// ---- reading them --------------------------------------------------------

/// Reads the lines in turn, and collects what is noticed. A ParseError of a
/// line has the column, and 1 for the line: which it is, the caller knows.
class LineDecoder {
 public:
  [[nodiscard]] std::expected<void, Error> first(std::string_view line,
                                                 const ReadContext& ctx);
  [[nodiscard]] std::expected<HeaderDraft, Error> header(
      std::string_view line, const ReadContext& ctx);
  /// Takes what the line holds from `budget` before it is made. Fast for a
  /// series that is spelled as the writer does (series_as_written).
  [[nodiscard]] std::expected<OtherLine, Error> other(std::string_view line,
                                                      MemoryBudget& budget,
                                                      const ReadContext& ctx);
  /// The same, by the JSON parser whatever the line is.
  [[nodiscard]] std::expected<OtherLine, Error> parsed(std::string_view line,
                                                       MemoryBudget& budget,
                                                       const ReadContext& ctx);

  /// `minor_newer`, what was left out, then what was ignored.
  [[nodiscard]] std::vector<Warning> warnings() &&;

 private:
  bool newer_ = false;
  std::vector<Warning> warnings_;
  json::Unknowns unknowns_;
};

}  // namespace mov::io::detail::session
