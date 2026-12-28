// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The lines of a session as values (docs/session-format.md), one line at a
// time: what belongs together across lines is session_read.cpp's. Private to
// src/io/json/.

#pragma once

#include <chrono>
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
#include "mov/core/timeseries.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::session {

// ---- line 2 --------------------------------------------------------------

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

/// A layer without its data.
struct StationsDraft {
  std::optional<FileType> kind;
  SessionRole role;
  SessionColor color;
  std::chrono::milliseconds time_shift;
  std::vector<SessionColumn> columns;
  /// Of the columns, as the file had them.
  std::vector<core::SeriesMeta> schema;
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

/// An answer without its series.
struct AnswerDraft {
  /// `series` is empty.
  SessionAnswer answer;
  std::vector<AnswerRole> roles;
  std::vector<core::SeriesMeta> schema;
};
/// An answer of the file: how many series it has further down, and what it is;
/// nullopt for one that is left out.
struct AnswerPart {
  std::size_t series;
  std::optional<AnswerDraft> answer;
};

/// Whose data a line has, by the places in the file.
struct ColumnOfLayer {
  std::size_t layer;
  std::size_t station;
  std::size_t column;
  friend bool operator==(const ColumnOfLayer&, const ColumnOfLayer&) = default;
};
struct ColumnOfAnswer {
  std::size_t answer;
  std::size_t column;
  friend bool operator==(const ColumnOfAnswer&,
                         const ColumnOfAnswer&) = default;
};
struct MarksOfLayer {
  std::size_t layer;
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

/// Reads the lines in turn, and collects what is noticed.
class LineDecoder {
 public:
  /// `number` is a line's, for the errors.
  [[nodiscard]] std::expected<void, Error> first(std::string_view line,
                                                 const ReadContext& ctx);
  [[nodiscard]] std::expected<HeaderDraft, Error> header(
      std::string_view line, const ReadContext& ctx);
  /// Takes what the line holds from `budget` before it is made.
  [[nodiscard]] std::expected<OtherLine, Error> other(std::string_view line,
                                                      std::size_t number,
                                                      MemoryBudget& budget,
                                                      const ReadContext& ctx);

  /// `minor_newer`, what was left out, then what was ignored.
  [[nodiscard]] std::vector<Warning> warnings() &&;

 private:
  bool newer_ = false;
  std::vector<Warning> warnings_;
  json::Unknowns unknowns_;
};

/// `error` as one of line `number` of the file: a line is parsed by itself.
[[nodiscard]] Error at_line(Error error, std::size_t number);

}  // namespace mov::io::detail::session
