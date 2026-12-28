// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "../input_file.hpp"
#include "../session_text.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/detail/line_source.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "session_decode.hpp"

namespace mov::io {

namespace {

namespace limits = session_limits;
namespace lines = detail::session;
using core::Overloaded;
using detail::fail;
using lines::MemoryBudget;

using Done = std::expected<void, Error>;

// A failure of the line that is read now: read_lines knows which it is.
[[nodiscard]] std::unexpected<Error> refuse(ParseErrc code,
                                            std::string_view what) {
  return fail(ParseError::make(code, {}, what));
}

// `error`, of one line that was read by itself, as one of line `number`.
[[nodiscard]] Error at_line(Error error, std::size_t number) {
  if (const auto* const parse = std::get_if<ParseError>(&error)) {
    return ParseError::make(parse->code(),
                            {.line = number, .column = parse->column()},
                            parse->context());
  }
  return error;
}

// The data lines in the order that the file must have them: by layer, station
// and column, then by answer and column.
class DataOrder {
 public:
  void add_layer(const lines::LayerLines& layer) { layers_.push_back(layer); }
  void add_answer(std::size_t series) { answers_.push_back(series); }

  // Whether `owner` is one that the file declares, in whatever order.
  [[nodiscard]] bool declares(const lines::DataOwner& owner) const {
    return std::visit(
        Overloaded{[this](const lines::ColumnOfLayer& of) {
                     const auto* const layer =
                         lines_of<lines::SeriesLines>(of.layer);
                     return layer != nullptr and
                            of.station.value() < layer->stations and
                            of.column.value() < layer->columns;
                   },
                   [this](const lines::MarksOfLayer& of) {
                     return lines_of<lines::MarkLine>(of.layer) != nullptr;
                   },
                   [this](const lines::ColumnOfAnswer& of) {
                     const std::size_t answer = std::to_underlying(of.answer);
                     return answer < answers_.size() and
                            of.column.value() < answers_[answer];
                   }},
        owner);
  }
  // Whether `owner` is a layer of a kind that is not known.
  [[nodiscard]] bool is_unknown(const lines::DataOwner& owner) const {
    return std::visit(
        Overloaded{[](const lines::ColumnOfAnswer& /*of*/) { return false; },
                   [this](const auto& of) {
                     return lines_of<lines::UnknownLines>(of.layer) != nullptr;
                   }},
        owner);
  }

  // The line that must come next; nullopt after the last.
  [[nodiscard]] std::optional<lines::DataOwner> next() {
    skip_empty();
    const core::ColumnIndex column{column_};
    if (layer_ < layers_.size()) {
      const lines::LayerInFile layer{layer_};
      if (std::holds_alternative<lines::MarkLine>(layers_[layer_])) {
        return lines::MarksOfLayer{.layer = layer};
      }
      return lines::ColumnOfLayer{.layer = layer,
                                  .station = core::StationIndex{row_},
                                  .column = column};
    }
    if (answer_ < answers_.size()) {
      return lines::ColumnOfAnswer{.answer = lines::AnswerInFile{answer_},
                                   .column = column};
    }
    return std::nullopt;
  }
  // Precondition: next() is not nullopt.
  void advance() {
    if (layer_ == layers_.size()) {
      ++column_;
      return;
    }
    const auto* const series =
        std::get_if<lines::SeriesLines>(&layers_[layer_]);
    if (series == nullptr) {
      ++layer_;
    } else if (++column_ == series->columns) {
      column_ = 0;
      ++row_;
    }
  }

 private:
  template <class Lines>
  [[nodiscard]] const Lines* lines_of(lines::LayerInFile layer) const {
    const std::size_t l = std::to_underlying(layer);
    return l < layers_.size() ? std::get_if<Lines>(&layers_[l]) : nullptr;
  }
  // Past the layers and answers that have no more lines.
  void skip_empty() {
    const auto is_over = [this](const lines::LayerLines& layer) {
      const auto* const series = std::get_if<lines::SeriesLines>(&layer);
      return std::holds_alternative<lines::UnknownLines>(layer) or
             (series != nullptr and row_ >= series->stations);
    };
    while (layer_ < layers_.size() and is_over(layers_[layer_])) {
      ++layer_;
      row_ = 0;
      column_ = 0;
    }
    if (layer_ == layers_.size()) {
      while (answer_ < answers_.size() and column_ >= answers_[answer_]) {
        ++answer_;
        column_ = 0;
      }
    }
  }

  std::vector<lines::LayerLines> layers_;
  std::vector<std::size_t> answers_;
  // Where the next line is: in the layers, then in the answers.
  std::size_t layer_ = 0;
  std::size_t row_ = 0;
  std::size_t column_ = 0;
  std::size_t answer_ = 0;
};

// The axes of the file, given to what has them at the end: each owner has its
// own copy, the last one the axis itself.
class Axes {
 public:
  void add(core::TimeAxis axis) { axes_.push_back({.times = std::move(axis)}); }
  [[nodiscard]] std::size_t size() const noexcept { return axes_.size(); }
  [[nodiscard]] std::size_t times_of(std::size_t axis) const {
    return axes_[axis].times.size();
  }

  // One more owner of `axis`; false when the memory does not allow a copy.
  [[nodiscard]] bool share(std::size_t axis, MemoryBudget& budget) {
    Axis& of = axes_[axis];
    ++of.owners;
    return of.owners == 1 or (budget.take(1, lines::axis_bytes) and
                              budget.take(of.times.size(), lines::time_bytes));
  }
  // Precondition: called once for each share().
  [[nodiscard]] core::TimeAxis take(std::size_t axis) {
    Axis& of = axes_[axis];
    --of.owners;
    return of.owners == 0 ? std::move(of.times) : of.times;
  }

 private:
  struct Axis {
    core::TimeAxis times;
    std::size_t owners = 0;
  };
  std::vector<Axis> axes_;
};

// The data of a layer of stations, as they come.
class TableData {
 public:
  explicit TableData(std::span<const lines::ColumnDraft> columns)
      : variables_{core::to_vector(
            columns | std::views::transform([](const lines::ColumnDraft& c) {
              return core::Variable{.meta = c.meta, .per_station = {}};
            }))} {}

  // The next series. A station's columns all have the axis of its first.
  Done add(core::ColumnIndex column, lines::SeriesLine series, Axes& axes,
           MemoryBudget& budget) {
    if (column == core::ColumnIndex{0}) {
      const auto [pooled, is_new] =
          pool_.try_emplace(series.axis, used_.size());
      if (is_new) {
        if (not axes.share(series.axis, budget)) {
          return refuse(ParseErrc::too_large, "memory");
        }
        used_.push_back(series.axis);
      }
      axis_of_.push_back(pooled->second);
    } else if (used_[axis_of_.back()] != series.axis) {
      return refuse(ParseErrc::bad_member, "another axis than the station's");
    }
    variables_[column.value()].per_station.push_back(std::move(series.samples));
    return {};
  }

  [[nodiscard]] std::expected<core::StationTable, core::TableError> table(
      std::vector<core::FileStation> stations, Axes& axes) && {
    return core::StationTable::make(
        std::move(variables_),
        core::to_vector(used_ |
                        std::views::transform([&axes](std::size_t axis) {
                          return axes.take(axis);
                        })),
        core::to_vector(std::views::zip(stations, axis_of_) |
                        std::views::transform([](auto&& row) {
                          auto&& [station, axis] = row;
                          return core::StationRow{.station = std::move(station),
                                                  .axis = axis};
                        })));
  }

 private:
  std::vector<core::Variable> variables_;
  // The axes of the file that it has, and each station's among them.
  std::vector<std::size_t> used_;
  std::map<std::size_t, std::size_t> pool_;
  std::vector<std::size_t> axis_of_;
};

// Takes the lines one after the other, and makes the session of them. Its
// errors are of the line that it was given last.
class SessionBuilder {
 public:
  SessionBuilder(lines::HeaderDraft header, std::uint64_t memory)
      : header_{std::move(header)},
        budget_{memory},
        layers_{
            core::to_vector(header_.layers | std::views::transform(data_for))} {
    std::ranges::for_each(header_.layers, [this](const lines::LayerPart& part) {
      order_.add_layer(part.lines);
    });
  }

  [[nodiscard]] MemoryBudget& budget() noexcept { return budget_; }

  Done add(lines::OtherLine line) {
    return std::visit(
        Overloaded{[](lines::UnknownLine /*line*/) -> Done { return {}; },
                   [this](auto&& part) {
                     return this->take(std::forward<decltype(part)>(part));
                   }},
        std::move(line));
  }

  // The session, once every line is there. It can be written: what is not in
  // the limits when it is, though it is as it was read, is no session.
  [[nodiscard]] std::expected<SessionFile, Error> finish() && {
    if (auto ok = check_answers(); not ok) {
      return std::unexpected{std::move(ok).error()};
    }
    if (order_.next()) {
      return refuse(ParseErrc::count_mismatch, "data that are not there");
    }
    return layers_made().and_then([this](std::vector<SessionLayer> layers) {
      return answers_made().and_then([&](std::vector<SessionAnswer> answers) {
        SessionFile session{.application = std::move(header_.application),
                            .saved = header_.saved,
                            .display = std::move(header_.display),
                            .work = {.layers = std::move(layers),
                                     .types = std::move(header_.types),
                                     .pairing = std::move(header_.pairing),
                                     .compare = std::move(header_.compare)},
                            .view = std::move(header_.view),
                            .answers = std::move(answers)};
        return check_session(session)
            .transform([&session] { return std::move(session); })
            .transform_error(lift<Error>);
      });
    });
  }

 private:
  // None for a layer that is left out.
  using LayerData =
      std::variant<std::monostate, TableData, std::vector<core::HighWaterMark>>;
  struct AnswerData {
    std::optional<lines::AnswerDraft> draft;
    std::vector<lines::SeriesLine> series;
  };
  // What the lines so far allow: answers, then axes, then data.
  enum class Phase : std::uint8_t { answers, axes, data };

  [[nodiscard]] static LayerData data_for(const lines::LayerPart& part) {
    if (not part.layer) {
      return std::monostate{};
    }
    return std::visit(
        Overloaded{[](const lines::StationsDraft& s) {
                     return LayerData{TableData{s.columns}};
                   },
                   [](const lines::MarksDraft& /*m*/) {
                     return LayerData{std::vector<core::HighWaterMark>{}};
                   }},
        part.layer->data);
  }

  // Whether as many answers came as line 2 says.
  [[nodiscard]] Done check_answers() const {
    return answers_.size() == header_.answers
               ? Done{}
               : refuse(ParseErrc::count_mismatch, "answers");
  }
  // To the lines after the answers.
  Done go_on(Phase to) {
    const bool first = phase_ == Phase::answers;
    phase_ = to;
    return first ? check_answers() : Done{};
  }

  Done take(lines::AnswerPart part) {
    if (phase_ != Phase::answers) {
      return refuse(ParseErrc::wrong_order, "answer");
    }
    if (answers_.size() == header_.answers) {
      return refuse(ParseErrc::count_mismatch, "answers");
    }
    order_.add_answer(part.series);
    answers_.push_back({.draft = std::move(part.answer), .series = {}});
    return {};
  }

  Done take(core::TimeAxis axis) {
    if (phase_ == Phase::data) {
      return refuse(ParseErrc::wrong_order, "axis");
    }
    return go_on(Phase::axes).transform([&] { axes_.add(std::move(axis)); });
  }

  Done take(lines::DataLine line) {
    if (auto ok = go_on(Phase::data); not ok) {
      return ok;
    }
    if (order_.is_unknown(line.owner)) {
      return {};
    }
    if (not order_.declares(line.owner)) {
      return refuse(ParseErrc::out_of_range, "no such series");
    }
    if (order_.next() != line.owner) {
      return refuse(ParseErrc::wrong_order, "series");
    }
    order_.advance();
    return std::visit(
        Overloaded{[&](const lines::MarksOfLayer& of) {
                     return take_marks(
                         of.layer, std::get<std::vector<core::HighWaterMark>>(
                                       std::move(line.data)));
                   },
                   [&](const auto& of) {
                     return this->take_series(
                         of, std::get<lines::SeriesLine>(std::move(line.data)));
                   }},
        line.owner);
  }

  Done take_marks(lines::LayerInFile layer,
                  std::vector<core::HighWaterMark> marks) {
    auto* const data = std::get_if<std::vector<core::HighWaterMark>>(
        &layers_[std::to_underlying(layer)]);
    if (data == nullptr) {
      return {};
    }
    const auto selected = selected_mark_of(layer);
    if (selected and *selected >= marks.size()) {
      return refuse(ParseErrc::out_of_range, "selected");
    }
    *data = std::move(marks);
    return {};
  }

  // The mark of this layer that is selected.
  [[nodiscard]] std::optional<std::size_t> selected_mark_of(
      lines::LayerInFile layer) const {
    const auto& selected = header_.view.selected;
    const auto* const mark =
        selected ? std::get_if<LayerMark>(&*selected) : nullptr;
    // Its place among the layers that are not left out.
    const auto place = std::ranges::count_if(
        std::span{header_.layers}.first(std::to_underlying(layer)),
        [](const lines::LayerPart& part) { return part.layer.has_value(); });
    return mark != nullptr and std::cmp_equal(mark->layer.value(), place)
               ? std::optional{mark->mark}
               : std::nullopt;
  }

  [[nodiscard]] Done check_series(const lines::SeriesLine& series) const {
    if (series.axis >= axes_.size()) {
      return refuse(ParseErrc::out_of_range, "no such axis");
    }
    if (series.samples.size() != axes_.times_of(series.axis)) {
      return refuse(ParseErrc::count_mismatch, "values and times");
    }
    return {};
  }

  Done take_series(const lines::ColumnOfLayer& of, lines::SeriesLine series) {
    return check_series(series).and_then([&] {
      auto* const data =
          std::get_if<TableData>(&layers_[std::to_underlying(of.layer)]);
      return data != nullptr
                 ? data->add(of.column, std::move(series), axes_, budget_)
                 : Done{};
    });
  }

  Done take_series(const lines::ColumnOfAnswer& of, lines::SeriesLine series) {
    return check_series(series).and_then([&]() -> Done {
      AnswerData& answer = answers_[std::to_underlying(of.answer)];
      if (not answer.draft) {
        return {};
      }
      if (not axes_.share(series.axis, budget_)) {
        return refuse(ParseErrc::too_large, "memory");
      }
      answer.series.push_back(std::move(series));
      return {};
    });
  }

  [[nodiscard]] std::expected<std::vector<SessionLayer>, Error> layers_made() {
    std::vector<SessionLayer> made;
    // A loop with a word: each layer gives its data away, and the first
    // failure ends it.
    for (auto&& [part, data] : std::views::zip(header_.layers, layers_)) {
      if (not part.layer) {
        continue;
      }
      auto layer = layer_of(*std::move(part.layer), std::move(data));
      if (not layer) {
        return std::unexpected{std::move(layer).error()};
      }
      made.push_back(*std::move(layer));
    }
    return made;
  }

  [[nodiscard]] std::expected<std::vector<SessionAnswer>, Error>
  answers_made() {
    std::vector<SessionAnswer> made;
    // A loop with a word: as layers_made().
    for (AnswerData& data : answers_) {
      if (not data.draft) {
        continue;
      }
      auto answer = answer_of(*std::move(data.draft), std::move(data.series));
      if (not answer) {
        return std::unexpected{std::move(answer).error()};
      }
      made.push_back(*std::move(answer));
    }
    return made;
  }

  [[nodiscard]] std::expected<SessionLayer, Error> layer_of(
      lines::LayerDraft draft, LayerData data) {
    using Made = std::variant<SessionStations, SessionMarks>;
    auto made = std::visit(
        Overloaded{
            [&](lines::StationsDraft s) -> std::expected<Made, Error> {
              auto table = std::get<TableData>(std::move(data))
                               .table(std::move(s.stations), axes_);
              if (not table) {
                return fail(detail::to_format_error(table.error()));
              }
              return SessionStations{
                  .kind = s.kind,
                  .role = s.role,
                  .color = s.color,
                  .time_shift = s.time_shift,
                  .columns = core::to_vector(
                      s.columns |
                      std::views::transform(&lines::ColumnDraft::settings)),
                  .table = core::Shared<core::StationTable>{*std::move(table)}};
            },
            [&](const lines::MarksDraft& m) -> std::expected<Made, Error> {
              return SessionMarks{
                  .unit = m.unit,
                  .classes = m.classes,
                  .intercept = m.intercept,
                  .band = m.band,
                  .marks = core::Shared<std::vector<core::HighWaterMark>>{
                      std::get<std::vector<core::HighWaterMark>>(
                          std::move(data))}};
            }},
        std::move(draft.data));
    return std::move(made).transform([&draft](Made of) {
      return SessionLayer{.name = std::move(draft.name),
                          .source = std::move(draft.source),
                          .shown = draft.shown,
                          .data = std::move(of)};
    });
  }

  [[nodiscard]] std::expected<SessionAnswer, Error> answer_of(
      lines::AnswerDraft draft, std::vector<lines::SeriesLine> series) {
    SessionAnswer answer = std::move(draft.answer);
    // A loop with a word: an axis is taken at each turn, and the first failure
    // ends it.
    for (auto&& [column, data] : std::views::zip(draft.columns, series)) {
      auto made =
          core::TimeSeries::make(axes_.take(data.axis), std::move(data.samples),
                                 std::move(column.meta));
      if (not made) {  // both were checked: no file gets here
        return refuse(ParseErrc::count_mismatch, "answer");
      }
      answer.series.push_back(
          {.role = column.role,
           .series = core::Shared<core::TimeSeries>{*std::move(made)}});
    }
    return answer;
  }

  lines::HeaderDraft header_;
  DataOrder order_;
  MemoryBudget budget_;
  Axes axes_;
  std::vector<LayerData> layers_;
  std::vector<AnswerData> answers_;
  Phase phase_ = Phase::answers;
};

[[nodiscard]] bool is_code(const Error& error, ParseErrc code) {
  const auto* const parse = std::get_if<ParseError>(&error);
  return parse != nullptr and parse->code() == code;
}

[[nodiscard]] std::expected<Read<SessionFile>, Error> read_lines(
    detail::ByteSource bytes, const ReadContext& ctx) {
  detail::LineSource source{std::move(bytes), limits::text_bytes, ctx.stop};
  lines::LineDecoder decoder;

  const auto first = source.next(limits::first_line_bytes);
  if (not first and not is_code(first.error(), ParseErrc::too_large)) {
    return std::unexpected{first.error()};
  }
  if (not first or not *first) {  // as detect_file has it
    return fail(detail::format_error(FormatErrc::not_this_format, ""));
  }
  if (auto ok = decoder.first(**first, ctx); not ok) {
    return std::unexpected{std::move(ok).error()};
  }

  const auto second = source.next(limits::header_line_bytes);
  if (not second) {
    return std::unexpected{second.error()};
  }
  if (not *second) {
    return fail(ParseError::make(ParseErrc::count_mismatch, {.line = 1},
                                 "data that are not there"));
  }
  const auto at_this_line = [&source](Error error) {
    return at_line(std::move(error), source.number());
  };
  auto header = decoder.header(**second, ctx);
  if (not header) {
    return std::unexpected{at_this_line(std::move(header).error())};
  }
  SessionBuilder session{*std::move(header),
                         std::min<std::uint64_t>(limits::memory_bytes,
                                                 ctx.limits.max_result_bytes)};

  // A loop with a word: a line is only there until the next is read.
  while (true) {
    const auto line = source.next(limits::line_bytes);
    if (not line) {
      return std::unexpected{line.error()};
    }
    if (not *line) {
      break;
    }
    auto taken = decoder.other(**line, session.budget(), ctx)
                     .and_then([&](lines::OtherLine part) {
                       return session.add(std::move(part));
                     });
    if (not taken) {
      return std::unexpected{at_this_line(std::move(taken).error())};
    }
  }
  return std::move(session)
      .finish()
      .transform([&decoder](SessionFile file) {
        return Read<SessionFile>{.value = std::move(file),
                                 .warnings = std::move(decoder).warnings()};
      })
      .transform_error(at_this_line);
}

}  // namespace

std::expected<Read<SessionFile>, Error> parse_session(
    std::span<const std::byte> bytes, const ReadContext& ctx) {
  return read_lines(detail::source_of(bytes), ctx);
}

std::expected<Read<SessionFile>, Error> read_session(
    const std::filesystem::path& path, const ReadContext& ctx) {
  auto file = detail::InputFile::open(path);
  if (not file) {
    return fail(std::move(file).error());
  }
  return read_lines(
      [&file](std::span<std::byte> out) -> std::expected<std::size_t, Error> {
        return file->read(out).transform_error(lift<Error>);
      },
      ctx);
}

}  // namespace mov::io
