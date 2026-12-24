// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/export.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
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

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/series_table.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace {

using SharedSeries = std::shared_ptr<const ShownSeries>;

// ---- What goes into the file, whatever its format ----

/// What a request wants of a chart.
struct Wanted {
  SeriesChoice series;
  /// nullopt for an image, which draws a series without samples too.
  std::optional<RangeChoice> samples;
};

/// The first and last time of some samples.
struct TimeEnds {
  core::Time first;
  core::Time last;
};

/// The ends of the series' samples in the range; nullopt without one. A
/// chart without a window shows no samples.
std::optional<TimeEnds> ends_of(const ShownSeries& shown, RangeChoice range,
                                const std::optional<core::TimeRange>& window) {
  const std::span<const core::Time> times = shown.series().times();
  core::Window in{.lo = 0, .hi = times.size()};
  if (range == RangeChoice::window) {
    if (not window) {
      return std::nullopt;
    }
    in = core::index_window(times, *window);
  }
  if (in.lo == in.hi) {
    return std::nullopt;
  }
  return TimeEnds{.first = times[in.lo], .last = times[in.hi - 1]};
}

/// A station that goes into the file, with the series it gives (at least
/// one).
struct Contributor {
  /// Its place in the compare set; nullopt for the Details station.
  std::optional<CompareSlot> slot;
  ExportStation station;
  std::vector<SharedSeries> series;
};

/// The stations that go into the file and the members that do not.
struct Selection {
  std::vector<Contributor> contributors;
  std::vector<SkippedMember> skipped;
};

/// Whether `series` give the request anything to write or draw.
bool gives_something(const std::vector<SharedSeries>& series,
                     const Wanted& wanted,
                     const std::optional<core::TimeRange>& window) {
  if (not wanted.samples) {
    return not series.empty();
  }
  return std::ranges::any_of(series, [&](const SharedSeries& s) {
    return ends_of(*s, *wanted.samples, window).has_value();
  });
}

Selection select(const StationSnapshot& chart, const Wanted& wanted) {
  std::vector<SharedSeries> series = core::to_vector(
      chart.series | std::views::filter([&](const ChartedSeries& s) {
        return s.shown or wanted.series == SeriesChoice::all;
      }) |
      std::views::transform(&ChartedSeries::series));
  Selection selection;
  if (gives_something(series, wanted, chart.window)) {
    selection.contributors.push_back(Contributor{.slot = std::nullopt,
                                                 .station = chart.station,
                                                 .series = std::move(series)});
  }
  return selection;
}

/// Series `i` of `display`, sharing the whole.
SharedSeries shared_series(const std::shared_ptr<const DisplayedSeries>& all,
                           std::size_t i) {
  return SharedSeries{all, &all->series[i]};
}

/// The member's series that are wanted, or why it has none.
std::expected<std::vector<SharedSeries>, SkipReason> series_of(
    const ReadyMember& member, Measure measure, SeriesChoice choice) {
  if (choice == SeriesChoice::all) {
    return core::to_vector(
        std::views::iota(std::size_t{0}, member.display->series.size()) |
        std::views::transform([&member](std::size_t i) {
          return shared_series(member.display, i);
        }));
  }
  const auto index = member_series(measure, *member.display);
  if (not index) {
    return std::unexpected{SkipReason{index.error()}};
  }
  return std::vector<SharedSeries>{shared_series(member.display, *index)};
}

Selection select(const CompareSnapshot& chart, const Wanted& wanted) {
  using Series = std::expected<std::vector<SharedSeries>, SkipReason>;
  Selection selection;
  for (std::size_t i = 0; i < chart.members.size(); ++i) {
    const std::optional<CompareSlot> slot = CompareSlot::make(i);
    const std::optional<CompareMember>& member = chart.members[i];
    if (not slot or not member) {
      continue;
    }
    const auto* ready = std::get_if<ReadyMember>(&member->state);
    if (ready != nullptr and not ready->shown and
        wanted.series == SeriesChoice::shown) {
      continue;  // hidden by the user, so not worth a word
    }
    Series series = std::visit(
        core::Overloaded{
            [](NotReady why) -> Series {
              return std::unexpected{SkipReason{why}};
            },
            [&](const ReadyMember& m) {
              return series_of(m, chart.measure, wanted.series);
            }},
        member->state);
    if (series and not gives_something(*series, wanted, chart.window)) {
      series = std::unexpected{SkipReason{NoSamples{}}};
    }
    if (series) {
      selection.contributors.push_back(Contributor{.slot = slot,
                                                   .station = member->station,
                                                   .series = *std::move(series)});
    } else {
      selection.skipped.push_back(
          SkippedMember{.slot = *slot,
                        .station = member->station.file,
                        .why = std::move(series).error()});
    }
  }
  return selection;
}

// ---- Whether the format can hold it ----

/// One series that goes into the file, by what the formats look at.
struct Column {
  const Contributor* of;
  const core::SeriesMeta* meta;

  [[nodiscard]] const core::StationKey& station() const {
    return of->station.file.id;
  }
  [[nodiscard]] std::string_view token() const {
    return core::token(meta->quantity());
  }
};

/// Station by station, series by series: io::assemble's order.
std::vector<Column> columns_of(std::span<const Contributor> contributors) {
  std::vector<Column> columns;
  for (const Contributor& c : contributors) {
    for (const SharedSeries& s : c.series) {
      columns.push_back(Column{.of = &c, .meta = &s->series().meta()});
    }
  }
  return columns;
}

using Problem = std::optional<ExportProblem>;

/// What the rows of a CSV say of their series, as they read.
auto cells(const Column& c) {
  const std::optional<core::Unit>& unit = c.meta->unit();
  return std::tuple{c.token(), unit ? core::symbol(*unit) : std::string_view{},
                    c.meta->datum()};
}

/// Two members of one id whose rows would not be told apart: in CSV, those
/// of one quantity, unit and datum (io::format_csv's precondition); in a
/// format of one table, any.
Problem duplicate_station(DataFormat format, std::span<const Column> columns) {
  for (auto b = columns.begin(); b != columns.end(); ++b) {
    const auto a = std::ranges::find_if(columns.begin(), b, [&](const Column& c) {
      return c.of != b->of and c.station() == b->station() and
             (format != DataFormat::csv or cells(c) == cells(*b));
    });
    if (a != b and a->of->slot and b->of->slot) {
      return DuplicateStation{.station = b->station(),
                              .first = *a->of->slot,
                              .second = *b->of->slot};
    }
  }
  return std::nullopt;
}

/// The first column whose station has an earlier one of the same token.
Problem duplicate_quantity(std::span<const Column> columns) {
  for (auto b = columns.begin(); b != columns.end(); ++b) {
    if (std::ranges::any_of(columns.begin(), b, [&](const Column& a) {
          return a.of == b->of and a.token() == b->token();
        })) {
      return io::DuplicateQuantity{.station = b->station(),
                                   .quantity = b->meta->quantity()};
    }
  }
  return std::nullopt;
}

std::optional<io::QuantityConflict> quantity_conflict(const Column& first,
                                                      const Column& later) {
  if (first.meta->quantity() == later.meta->quantity()) {
    return std::nullopt;
  }
  return io::QuantityConflict{.station = later.station(),
                              .token = std::string{later.token()},
                              .first_station = first.station()};
}

std::optional<io::DatumConflict> datum_conflict(const Column& first,
                                                const Column& later) {
  if (first.meta->datum() == later.meta->datum()) {
    return std::nullopt;
  }
  return io::DatumConflict{.station = later.station(),
                           .quantity = later.meta->quantity(),
                           .found = later.meta->datum(),
                           .first_station = first.station(),
                           .expected = first.meta->datum()};
}

/// io::to_unit_of's rule: no unit converts to no unit alone.
std::optional<io::UnitConflict> unit_conflict(const Column& first,
                                              const Column& later) {
  const std::optional<core::Unit>& to = first.meta->unit();
  const std::optional<core::Unit>& from = later.meta->unit();
  if (from == to or (from and to and core::conversion(*from, *to))) {
    return std::nullopt;
  }
  return io::UnitConflict{.station = later.station(),
                          .quantity = later.meta->quantity(),
                          .found = from,
                          .first_station = first.station(),
                          .expected = to};
}

/// Each column against the first of its token, as a table's variable is made
/// (io::assemble): the first conflict `conflict` finds, as a `Refusal`.
template <class Refusal, class Conflict>
Problem first_conflict(std::span<const Column> columns, Conflict conflict) {
  for (const Column& later : columns) {
    const auto first =
        std::ranges::find(columns, later.token(), &Column::token);
    if (auto found = conflict(*first, later)) {
      return Refusal{*std::move(found)};
    }
  }
  return std::nullopt;
}

Problem imeds_series_per_station(std::span<const Column> columns) {
  const auto second = std::ranges::adjacent_find(columns, {}, &Column::of);
  if (second == columns.end()) {
    return std::nullopt;
  }
  return ImedsOneSeriesPerStation{.station = second->station()};
}

Problem imeds_quantities(std::span<const Column> columns) {
  const auto other = std::ranges::find_if(columns, [&](const Column& c) {
    return c.meta->quantity() != columns.front().meta->quantity();
  });
  if (other == columns.end()) {
    return std::nullopt;
  }
  return ImedsOneQuantity{.first = columns.front().meta->quantity(),
                          .other = other->meta->quantity()};
}

/// The first problem, in ExportProblem's order.
Problem problem_of(DataFormat format, std::span<const Column> columns) {
  const Problem any = duplicate_station(format, columns).or_else([&] {
    return duplicate_quantity(columns);
  });
  if (any) {
    return any;
  }
  switch (format) {
    case DataFormat::csv:
      return std::nullopt;
    case DataFormat::imeds:
      return imeds_series_per_station(columns)
          .or_else([&] { return imeds_quantities(columns); })
          .or_else([&] {
            return first_conflict<ImedsMixedDatums>(columns, datum_conflict);
          })
          .or_else([&] {
            return first_conflict<ImedsUnitConflict>(columns, unit_conflict);
          });
    case DataFormat::station_netcdf:
      break;
  }
  return first_conflict<NetcdfQuantityConflict>(columns, quantity_conflict)
      .or_else([&] {
        return first_conflict<NetcdfMixedDatums>(columns, datum_conflict);
      })
      .or_else([&] {
        return first_conflict<NetcdfUnitConflict>(columns, unit_conflict);
      });
}

// ---- The tables ----

PlannedTable one_table(std::span<const Contributor> contributors) {
  return core::to_vector(
      contributors | std::views::transform([](const Contributor& c) {
        return PlannedStation{.station = c.station.file, .series = c.series};
      }));
}

/// What a CSV table's rows have in common. Datum tokens, not a chart's
/// AxisDatum: each row names its own station, so STND is true of two.
struct ExportColumnKey {
  core::QuantityId quantity;
  std::optional<core::Unit> unit;
  std::optional<core::VerticalDatum> datum;
  friend bool operator==(const ExportColumnKey&,
                         const ExportColumnKey&) = default;
};

ExportColumnKey key_of(const core::SeriesMeta& meta) {
  return {.quantity = meta.quantity(),
          .unit = meta.unit(),
          .datum = meta.datum()};
}

/// One table per key, in the order the keys are first met. A station is in a
/// table once: duplicate_quantity has ruled out a second series of its key.
std::vector<PlannedTable> table_per_key(
    std::span<const Contributor> contributors) {
  std::vector<ExportColumnKey> keys;
  std::vector<PlannedTable> tables;
  for (const Contributor& c : contributors) {
    for (const SharedSeries& s : c.series) {
      ExportColumnKey key = key_of(s->series().meta());
      const auto k = static_cast<std::size_t>(std::ranges::find(keys, key) -
                                              keys.begin());
      if (k == keys.size()) {
        keys.push_back(std::move(key));
        tables.emplace_back();
      }
      tables[k].push_back(
          PlannedStation{.station = c.station.file, .series = {s}});
    }
  }
  return tables;
}

std::vector<PlannedTable> tables_of(DataFormat format,
                                    std::span<const Contributor> contributors) {
  const bool compare = contributors.front().slot.has_value();
  if (compare and format == DataFormat::csv) {
    return table_per_key(contributors);
  }
  return {one_table(contributors)};
}

// ---- File names ----

/// A part of a file name that comes from a file or a provider.
struct NamePart {
  std::string text;
  /// Something was replaced, cut or trimmed.
  bool changed;
};

/// Characters that a file system refuses, that a URL reads as syntax (the
/// save dialog takes a URL), or that a reader cannot see.
constexpr bool unsafe_in_name(char32_t c) noexcept {
  constexpr std::u32string_view refused = U"\"*/:<>?\\|#%";
  const auto within = [c](char32_t lo, char32_t hi) {
    return c >= lo and c <= hi;
  };
  return within(0x00, 0x1F) or within(0x7F, 0x9F) or  // controls
         refused.contains(c) or                       //
         c == 0x061C or within(0x200B, 0x200F) or     // zero width, marks
         within(0x2028, 0x202E) or                    // separators, overrides
         within(0x2060, 0x206F) or                    // invisible, isolates
         c == 0xFEFF or within(0xFFF9, 0xFFFF);       // specials
}

NamePart name_part(std::string_view raw) {
  constexpr std::size_t max_bytes = 64;
  std::string text;
  for (std::string_view rest = raw; not rest.empty();) {
    const auto c = core::utf8_decode(rest);
    const std::size_t length = c ? c->length : 1;
    const bool keep = c and not unsafe_in_name(c->code_point);
    const std::string_view piece = keep ? rest.substr(0, length) : "_";
    if (text.size() + piece.size() > max_bytes) {
      break;
    }
    if (keep or not text.ends_with('_')) {
      text += piece;
    }
    rest.remove_prefix(length);
  }
  // Windows drops a name's last spaces and dots.
  constexpr std::string_view trimmed = " ._";
  text.erase(text.find_last_not_of(trimmed) + 1);
  text.erase(0, text.find_first_not_of(trimmed));
  const bool changed = text != raw;
  return {.text = std::move(text), .changed = changed};
}

std::string project_stem(const ProjectStationRef& ref,
                         const core::FileStation& file) {
  const NamePart name = name_part(file.name.view());
  const NamePart id = name_part(file.id.view());
  std::string stem = "project";
  if (not name.text.empty()) {
    stem += '-' + name.text;
  }
  if (file.id.view() != file.name.view() and not id.text.empty()) {
    stem += '-' + id.text;
  }
  if (name.changed or id.changed) {
    stem += std::format("-{}", std::uint64_t{ref.station} + 1);
  }
  return stem;
}

/// `t`'s UTC day, "20261224"; nullopt outside the years 0000-9999.
std::optional<std::string> day_text(core::Time t) {
  using namespace std::chrono;
  constexpr sys_days first{year{0} / January / 1};
  constexpr sys_days end{year{10000} / January / 1};
  if (t < first or t >= end) {
    return std::nullopt;
  }
  const year_month_day day{floor<days>(t)};
  return std::format("{:04}{:02}{:02}", int{day.year()},
                     unsigned{day.month()}, unsigned{day.day()});
}

std::string_view extension(DataFormat format) {
  switch (format) {
    case DataFormat::csv:
      return "csv";
    case DataFormat::imeds:
      return "imeds";
    case DataFormat::station_netcdf:
      break;
  }
  return "nc";
}
std::string_view extension(ImageFormat format) {
  return format == ImageFormat::png ? "png" : "pdf";
}

/// ExportPlan::file_name. Precondition: a contributor.
std::string proposed_name(std::span<const Contributor> contributors,
                          const std::optional<TimeEnds>& ends,
                          std::string_view extension) {
  std::string name =
      contributors.front().slot
          ? std::format("compare-{}-station{}", contributors.size(),
                        contributors.size() == 1 ? "" : "s")
          : file_stem(contributors.front().station);
  const auto first = ends.and_then([](TimeEnds e) { return day_text(e.first); });
  const auto last = ends.and_then([](TimeEnds e) { return day_text(e.last); });
  if (first and last) {
    name += std::format("-{}-{}", *first, *last);
  }
  return std::format("{}.{}", name, extension);
}

/// The first and last sample that will be written.
std::optional<TimeEnds> ends_of(std::span<const Contributor> contributors,
                                RangeChoice range,
                                const std::optional<core::TimeRange>& window) {
  std::optional<TimeEnds> all;
  for (const Contributor& c : contributors) {
    for (const SharedSeries& s : c.series) {
      if (const auto ends = ends_of(*s, range, window)) {
        all = TimeEnds{
            .first = std::ranges::min(all.value_or(*ends).first, ends->first),
            .last = std::ranges::max(all.value_or(*ends).last, ends->last)};
      }
    }
  }
  return all;
}

}  // namespace

namespace detail {

/// The one maker of plans; it is called only once nothing is refused.
struct ExportPlanner {
  using Window = std::optional<core::TimeRange>;

  static std::expected<ExportPlan, ExportProblem> plan(
      const DataExport& request, Selection chosen, const Window& window) {
    const std::span<const Contributor> contributors = chosen.contributors;
    if (Problem problem =
            problem_of(request.format, columns_of(contributors))) {
      return std::unexpected{*std::move(problem)};
    }
    return ExportPlan{
        DataPlan{request.format, tables_of(request.format, contributors),
                 request.range == RangeChoice::window ? window : std::nullopt},
        std::move(chosen.skipped),
        proposed_name(contributors,
                      ends_of(contributors, request.range, window),
                      extension(request.format))};
  }

  static std::expected<ExportPlan, ExportProblem> plan(
      const ImageExport& request, Selection chosen, const Window& window) {
    const auto ends = window.transform([](const core::TimeRange& w) {
      return TimeEnds{.first = w.begin(),
                      .last = w.end() - core::Time::duration{1}};
    });
    return ExportPlan{ImagePlan{request.format}, std::move(chosen.skipped),
                      proposed_name(chosen.contributors, ends,
                                    extension(request.format))};
  }
};

}  // namespace detail

std::expected<ExportPlan, ExportProblem> plan_export(
    const ExportRequest& request, const ExportSnapshot& snapshot) {
  const Wanted wanted = std::visit(
      core::Overloaded{[](const DataExport& data) {
                         return Wanted{.series = data.series,
                                       .samples = data.range};
                       },
                       [](const ImageExport&) {
                         return Wanted{.series = SeriesChoice::shown,
                                       .samples = std::nullopt};
                       }},
      request);
  return std::visit(
      [&](const auto& asked,
          const auto& chart) -> std::expected<ExportPlan, ExportProblem> {
        Selection chosen = select(chart, wanted);
        if (chosen.contributors.empty()) {
          return std::unexpected{
              NothingToExport{.skipped = std::move(chosen.skipped)}};
        }
        return detail::ExportPlanner::plan(asked, std::move(chosen),
                                           chart.window);
      },
      request, snapshot);
}

namespace {

std::expected<core::StationTable, io::AssembleError> assembled(
    const PlannedTable& planned, const std::optional<core::TimeRange>& only) {
  auto stations = core::to_vector(
      planned | std::views::transform([&only](const PlannedStation& p) {
        return io::StationColumns{
            .station = p.station,
            .columns = core::to_vector(
                p.series | std::views::transform([&only](const SharedSeries& s) {
                  return only ? core::slice(s->series(), *only) : s->series();
                }))};
      }));
  return io::assemble(std::move(stations))
      .transform([](io::InstantSeries made) { return std::move(made.table); });
}

}  // namespace

std::expected<PreparedExport, io::AssembleError> prepare_export(
    const DataPlan& plan) {
  std::vector<core::StationTable> tables;
  tables.reserve(plan.tables().size());
  for (const PlannedTable& planned : plan.tables()) {
    auto table = assembled(planned, plan.only());
    if (not table) {
      return std::unexpected{std::move(table).error()};
    }
    tables.push_back(*std::move(table));
  }
  switch (plan.format()) {
    case DataFormat::csv:
      return CsvTables{std::move(tables)};
    case DataFormat::imeds:
      return ImedsTable{std::move(tables.front())};
    case DataFormat::station_netcdf:
      break;
  }
  return StationNetcdfTable{std::move(tables.front())};
}

std::string file_stem(const ExportStation& station) {
  return std::visit(
      core::Overloaded{
          []<core::Provider P>(const CatalogRef<P>& ref) {
            return std::format("{}-{}", core::to_token(P::source),
                               name_part(ref.id.value()).text);
          },
          [&station](const ProjectStationRef& ref) {
            return project_stem(ref, station.file);
          }},
      station.ref);
}

}  // namespace mov::view
