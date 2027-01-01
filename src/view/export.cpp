// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/export.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <concepts>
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
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/error.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/time_span.hpp"

namespace mov::view {

namespace {

/// A station of a layer, by its own name and its layer's: "Shell Beach (Fine
/// mesh)", or the layer's alone where the file only repeats its id.
NamedStation with_layer(const ExportStation& station) {
  const NamedStation& own = station.named();
  if (station.layer().empty()) {
    return own;
  }
  const bool nameless = own.name.empty() or own.name.view() == own.id.view();
  return {.id = own.id,
          .name = nameless ? station.layer()
                           // Texts of a file make another.
                           : core::StationText::make(
                                 std::format("{} ({})", own.name.view(),
                                             station.layer().view()))
                                 .value()};
}

/// `id` as none of `taken` has it: with its layer behind it, and then a number.
core::StationKey apart_from(std::span<const ExportStation> taken,
                            const core::StationKey& id,
                            const core::StationText& layer) {
  const auto is_free = [taken](const core::StationKey& key) {
    return std::ranges::none_of(taken, [&key](const ExportStation& other) {
      return other.named().id == key;
    });
  };
  if (is_free(id)) {
    return id;
  }
  const auto key = [](std::string text) {
    // Of texts of a file, and not empty.
    return core::StationKey::make(std::move(text)).value();
  };
  core::StationKey of_layer =
      layer.empty() ? id : key(std::format("{}_{}", id.view(), layer.view()));
  if (is_free(of_layer)) {
    return of_layer;
  }
  const auto numbered = [&](std::size_t n) {
    return key(std::format("{}_{}", of_layer.view(), n));
  };
  // One more than are taken: one of them is free.
  const auto numbers = std::views::iota(std::size_t{2}, taken.size() + 3);
  return numbered(*std::ranges::find_if(
      numbers, [&](std::size_t n) { return is_free(numbered(n)); }));
}

}  // namespace

std::vector<ExportStation> stations_of(const DetailsSnapshot& chart) {
  std::vector<ExportStation> stations;
  // A loop: distinct in the chart's order, which no algorithm keeps.
  for (const ChartedSeries& s : chart.series) {
    if (not std::ranges::contains(
            stations, s.station.ref(),
            [](const ExportStation& station) { return station.ref(); })) {
      stations.push_back(s.station);
    }
  }
  if (stations.size() < 2) {
    return stations;
  }
  std::vector<ExportStation> apart;
  apart.reserve(stations.size());
  // A loop: each is named apart from those before it.
  for (const ExportStation& station : stations) {
    NamedStation named = with_layer(station);
    named.id = apart_from(apart, named.id, station.layer());
    apart.push_back(station.called(std::move(named)));
  }
  return apart;
}

namespace {

using SharedSeries = std::shared_ptr<const ShownSeries>;

// ---- What goes into the file, whatever its format ----

/// All of a series' samples.
struct EverySample {};
/// None: those of a window that the chart does not have.
struct NoSample {};
/// All, those in a time range, or none.
using Extent = std::variant<EverySample, core::TimeRange, NoSample>;

/// Which samples an export holds.
struct Samples {
  Extent extent;
  /// IMEDS writes no Missing and no Dry, and a compare chart draws no line
  /// without a value.
  bool values_only;
};

/// What a request wants of a chart.
struct Wanted {
  SeriesChoice series{};
  /// nullopt for an image of one station, which has its series without samples
  /// too.
  std::optional<Samples> samples;
  /// Whether predictions can stand in for observations: not in an IMEDS file.
  bool stand_ins{};
  /// Whether series computed from others go in: not in data
  /// (docs/station-netcdf.md section 6).
  bool computed{};
  /// Whether a computed series that is asked for brings the two that it is
  /// computed from: they are hidden at first, and all that a file has of it.
  /// Not in an IMEDS file, which holds one series of a station.
  bool components{};
};

using Window = std::optional<core::TimeRange>;

/// All that `chart` spans.
Extent whole(const DetailsSnapshot& /*chart*/) { return EverySample{}; }
Extent whole(const CompareSnapshot& chart) {
  return chart.span ? Extent{*chart.span} : EverySample{};
}

/// The samples of a data export.
template <class Snapshot>
Samples samples_of(const DataExport& request, const Snapshot& chart) {
  const Extent in_window = chart.window ? Extent{*chart.window} : NoSample{};
  return {
      .extent = request.range == RangeChoice::window ? in_window : whole(chart),
      .values_only = request.format == DataFormat::imeds};
}

/// The samples that give a series its place in an image of `chart`.
std::optional<Samples> drawn_samples(const DetailsSnapshot& /*chart*/) {
  return std::nullopt;
}
std::optional<Samples> drawn_samples(const CompareSnapshot& chart) {
  return Samples{.extent = whole(chart), .values_only = true};
}

/// The ends of the series' samples that are wanted; nullopt without one.
std::optional<TimeSpan> ends_of(const ShownSeries& shown,
                                const Samples& wanted) {
  const std::span<const core::Time> times =
      wanted.values_only ? shown.plot().times() : shown.series().times();
  core::Window in{.lo = 0, .hi = times.size()};
  if (const auto* const range = std::get_if<core::TimeRange>(&wanted.extent)) {
    in = core::index_window(times, *range);
  }
  if (std::holds_alternative<NoSample>(wanted.extent) or in.lo == in.hi) {
    return std::nullopt;
  }
  return TimeSpan{.first = times[in.lo], .last = times[in.hi - 1]};
}

/// A station that goes into the file, with the series it gives (at least
/// one).
struct Contributor {
  /// Its place in the compare set; nullopt for a station of the Details
  /// chart.
  std::optional<CompareSlot> slot;
  ExportStation station;
  std::vector<SharedSeries> series;
};

/// The stations that go into the file and the members that do not.
struct Selection {
  /// The chart's series, or the set's members; and those the request asks
  /// for, which are not hidden from it.
  std::size_t offered{0};
  std::size_t asked{0};
  /// Series are asked for, all of them computed, and those do not go in.
  bool only_computed{false};
  std::vector<Contributor> contributors;
  std::vector<SkippedMember> skipped;
  /// The contributors with predictions for observations.
  std::vector<NamedMember> stand_ins;
  /// MemberNotes::computed.
  std::vector<std::string> computed;
};

bool is_computed(const SharedSeries& s) { return is_computed(s->origin()); }

/// Whether there are some, and each is computed from others.
bool all_computed(std::span<const SharedSeries> series) {
  return not series.empty() and std::ranges::all_of(series, is_computed);
}

/// Whether one of `asked` is computed from `s`.
bool brings(std::span<const SharedSeries> asked, const SharedSeries& s) {
  return std::ranges::any_of(asked, [&s](const SharedSeries& one) {
    return is_computed_from(one->origin(), s->origin());
  });
}

/// The series of `asked` with the components that they bring of `all`, which
/// has them too. A file's columns are in the file's order, whatever the
/// display's is, and before any other series.
std::vector<SharedSeries> with_components(std::vector<SharedSeries> asked,
                                          std::span<const SharedSeries> all,
                                          const Wanted& wanted) {
  if (wanted.components) {
    const std::vector<SharedSeries> brought = core::to_vector(
        all | std::views::filter([&asked](const SharedSeries& s) {
          return brings(asked, s) and not std::ranges::contains(asked, s);
        }));
    asked.insert(asked.end(), brought.begin(), brought.end());
  }
  if (not wanted.computed) {
    std::ranges::stable_sort(asked, {}, [](const SharedSeries& s) {
      const auto* const own = std::get_if<FromColumn>(&s->origin());
      return own != nullptr ? std::pair{false, own->column}
                            : std::pair{true, core::ColumnIndex{}};
    });
  }
  return asked;
}

/// `series` without those that are computed, whose names `computed` gets, once
/// each; all of them where such series are wanted.
std::vector<SharedSeries> without_computed(std::vector<SharedSeries> series,
                                           const Wanted& wanted,
                                           std::vector<std::string>& computed) {
  if (wanted.computed) {
    return series;
  }
  std::ranges::copy_if(series | std::views::filter(is_computed) |
                           std::views::transform([](const SharedSeries& s) {
                             return series_label(*s);
                           }),
                       std::back_inserter(computed),
                       [&computed](const std::string& name) {
                         return not std::ranges::contains(computed, name);
                       });
  std::erase_if(series, is_computed);
  return series;
}

/// The series that give the request something to write or draw (NoSamples).
std::vector<SharedSeries> with_samples(std::vector<SharedSeries> series,
                                       const Wanted& wanted) {
  if (wanted.samples) {
    std::erase_if(series, [&](const SharedSeries& s) {
      return not ends_of(*s, *wanted.samples);
    });
  }
  return series;
}

/// The series of `station` that are asked for, with the components that they
/// bring: of its own alone, as another file has columns of the same places.
std::vector<SharedSeries> asked_of(const DetailsSnapshot& chart,
                                   const ExportStation& station,
                                   const Wanted& wanted) {
  const auto is_own = [&station](const ChartedSeries& s) {
    return s.station.ref() == station.ref();
  };
  const auto is_asked = [&wanted](const ChartedSeries& s) {
    return s.shown or wanted.series == SeriesChoice::all;
  };
  return with_components(
      core::to_vector(chart.series | std::views::filter(is_own) |
                      std::views::filter(is_asked) |
                      std::views::transform(&ChartedSeries::series)),
      core::to_vector(chart.series | std::views::filter(is_own) |
                      std::views::transform(&ChartedSeries::series)),
      wanted);
}

Selection select(const DetailsSnapshot& chart, const Wanted& wanted) {
  std::vector<Contributor> asked = core::to_vector(
      stations_of(chart) | std::views::transform([&](ExportStation& station) {
        std::vector<SharedSeries> series = asked_of(chart, station, wanted);
        return Contributor{.slot = std::nullopt,
                           .station = std::move(station),
                           .series = std::move(series)};
      }));
  const auto series_asked = core::to_vector(
      asked | std::views::transform(&Contributor::series) | std::views::join);
  Selection selection{
      .offered = chart.series.size(),
      .asked = series_asked.size(),
      .only_computed = not wanted.computed and all_computed(series_asked),
      .contributors = {},
      .skipped = {},
      .stand_ins = {},
      .computed = {}};
  selection.contributors = core::filter_map(
      asked, [&](Contributor& station) -> std::optional<Contributor> {
        station.series =
            with_samples(without_computed(std::move(station.series), wanted,
                                          selection.computed),
                         wanted);
        return station.series.empty() ? std::nullopt
                                      : std::optional{std::move(station)};
      });
  return selection;
}

/// What a member has under a measure.
struct Offered {
  /// Whose the series are.
  ExportStation station;
  std::vector<SharedSeries> all;
  std::expected<SharedSeries, SitsOut> drawn;
};

std::vector<SharedSeries> all_of(
    const std::shared_ptr<const DisplayedSeries>& display) {
  return core::to_vector(
      display->series | std::views::transform([&display](const ShownSeries& s) {
        return SharedSeries{display, &s};
      }));
}

/// What `member` has under `measure`, of its own or of the run's; the reason
/// when it has nothing of the run.
std::expected<Offered, SitsOut> offered_by(const ReadyMember& member,
                                           const Measure& measure) {
  using Out = std::expected<Offered, SitsOut>;
  return std::visit(
      core::Overloaded{
          [&](OwnSeries) -> Out {
            const auto* const own = std::get_if<SeriesMeasure>(&measure);
            assert(own != nullptr);
            return Offered{.station = member.station,
                           .all = all_of(member.display),
                           .drawn = member_series(
                               own != nullptr ? *own : SeriesMeasure::observed,
                               member.display)};
          },
          [&](const RunOfMember& run) -> Out {
            if (not is_difference(measure)) {
              return Offered{.station = run.station,
                             .all = all_of(run.lines.run),
                             .drawn = run.lines.model};
            }
            std::vector<SharedSeries> all = all_of(member.display);
            if (run.lines.minus_observed) {
              all.push_back(*run.lines.minus_observed);
            }
            return Offered{.station = member.station,
                           .all = std::move(all),
                           .drawn = run.lines.minus_observed};
          },
          [](const SitsOut& why) -> Out { return std::unexpected{why}; }},
      member.gives);
}

/// The series of `offered` that go into the file, or why it gives none.
/// `computed` as without_computed has it.
std::expected<std::vector<SharedSeries>, SkipReason> series_of(
    const Offered& offered, const Wanted& wanted,
    std::vector<std::string>& computed) {
  std::vector<SharedSeries> series;
  if (wanted.series == SeriesChoice::all) {
    series = offered.all;
  } else {
    if (not offered.drawn) {
      return std::unexpected{SkipReason{offered.drawn.error()}};
    }
    series.push_back(*offered.drawn);
  }
  series = with_components(std::move(series), offered.all, wanted);
  if (not wanted.computed and all_computed(series)) {
    return std::unexpected{SkipReason{OnlyComputed{}}};
  }
  series = with_samples(without_computed(std::move(series), wanted, computed),
                        wanted);
  if (series.empty()) {
    return std::unexpected{SkipReason{NoSamples{}}};
  }
  return series;
}

/// Whether all of `series` are predictions in place of observations.
bool stands_in(const Measure& measure, std::span<const SharedSeries> series) {
  return std::ranges::all_of(series, [&measure](const SharedSeries& s) {
    return is_stand_in(measure, *s);
  });
}

/// Puts `next`, a station of a run, with `all`, but for what they have already:
/// two members can have one, and it goes into the file once.
void put_once(std::vector<Contributor>& all, Contributor next) {
  const auto same =
      std::ranges::find(all, next.station.ref(),
                        [](const Contributor& c) { return c.station.ref(); });
  if (same == all.end()) {
    all.push_back(std::move(next));
    return;
  }
  const auto key = [&id = next.station.named().id](const SharedSeries& s) {
    return io::csv_row_key(id, s->series().meta());
  };
  std::ranges::copy_if(next.series, std::back_inserter(same->series),
                       [&](const SharedSeries& s) {
                         return not std::ranges::contains(same->series, key(s),
                                                          key);
                       });
}

Selection select(const CompareSnapshot& chart, const Wanted& wanted) {
  Selection selection;
  for (const auto& [slot, member] :
       std::views::zip(CompareSlot::all, chart.members)) {
    if (not member) {
      continue;
    }
    // A copy: clang-tidy takes the binding itself, used in the lambdas below,
    // for an uninitialized value.
    const CompareSlot at = slot;
    ++selection.offered;
    if (not member->shown and wanted.series == SeriesChoice::shown) {
      continue;  // hidden by the user, so not worth a word
    }
    ++selection.asked;
    const auto skip = [&](const NamedStation& station, const SkipReason& why) {
      selection.skipped.push_back(
          SkippedMember{.slot = at, .station = station, .why = why});
    };
    std::visit(core::Overloaded{
                   [&](const WaitingMember& m) {
                     std::visit([&](auto why) { skip(m.station, why); }, m.why);
                   },
                   [&](const ReadyMember& m) {
                     const auto offered = offered_by(m, chart.measure);
                     if (not offered) {
                       skip(m.station.named(), offered.error());
                       return;
                     }
                     auto series =
                         series_of(*offered, wanted, selection.computed);
                     if (not series) {
                       skip(m.station.named(), series.error());
                       return;
                     }
                     if (stands_in(chart.measure, *series)) {
                       if (not wanted.stand_ins) {
                         skip(m.station.named(), OnlyPredictions{});
                         return;
                       }
                       selection.stand_ins.push_back(NamedMember{
                           .slot = at, .station = m.station.named()});
                     }
                     Contributor made{.slot = at,
                                      .station = offered->station,
                                      .series = *std::move(series)};
                     if (std::holds_alternative<ModelMeasure>(chart.measure)) {
                       put_once(selection.contributors, std::move(made));
                     } else {
                       selection.contributors.push_back(std::move(made));
                     }
                   }},
               member->state);
  }
  return selection;
}

/// What a chart calls it when all of it is hidden.
constexpr NothingReason hidden_in(const DetailsSnapshot& /*chart*/) {
  return NothingReason::all_hidden;
}
constexpr NothingReason hidden_in(const CompareSnapshot& /*chart*/) {
  return NothingReason::members_hidden;
}

/// Whether every member is left out for a reason `Why`; also without one.
template <class Why>
bool all_skipped_for(const Selection& chosen) {
  return std::ranges::all_of(chosen.skipped, [](const SkippedMember& m) {
    return std::holds_alternative<Why>(m.why);
  });
}

/// Why `chosen` of a chart, which has no contributor, has none. `hidden` is
/// the chart's hidden_in.
NothingReason nothing_reason(const Selection& chosen, const Wanted& wanted,
                             NothingReason hidden) {
  if (chosen.offered == 0) {
    return NothingReason::nothing_there;
  }
  if (chosen.asked == 0) {
    return hidden;
  }
  if (chosen.only_computed) {
    return NothingReason::only_computed;
  }
  if (not chosen.skipped.empty() and all_skipped_for<OnlyComputed>(chosen)) {
    return NothingReason::only_computed;
  }
  if (not chosen.skipped.empty() and all_skipped_for<OnlyPredictions>(chosen)) {
    return NothingReason::only_predictions;
  }
  if (not all_skipped_for<NoSamples>(chosen)) {
    return NothingReason::members_left_out;
  }
  if (wanted.samples and
      std::holds_alternative<NoSample>(wanted.samples->extent)) {
    return NothingReason::no_window;
  }
  return NothingReason::no_samples;
}

// ---- Whether the format can hold it ----

using Problem = std::optional<ExportProblem>;

const core::StationKey& id_of(const Contributor& c) {
  return c.station.named().id;
}

/// Station by station, series by series: io::assemble's order.
std::vector<io::TableColumn> columns_of(
    std::span<const Contributor> contributors) {
  const auto columns_at = [](const Contributor& c) {
    return c.series | std::views::transform([&c](const SharedSeries& s) {
             return io::TableColumn{.station = &id_of(c),
                                    .meta = &s->series().meta()};
           });
  };
  return core::to_vector(contributors | std::views::transform(columns_at) |
                         std::views::join);
}

/// The first column that io's `rule` does not let join those before it. A
/// loop: it keeps what the rule reads of the columns so far.
template <class Rule>
Problem first_refused(std::span<const io::TableColumn> columns, Rule rule) {
  io::TableRepresentatives earlier;
  for (const io::TableColumn& column : columns) {
    if (auto found = rule(earlier, column)) {
      return ExportProblem{*std::move(found)};
    }
    earlier.add(column);
  }
  return std::nullopt;
}

/// Whether a CSV would have rows of `a` and `b` that read alike.
bool share_csv_rows(const Contributor& a, const Contributor& b) {
  const auto key = [](const Contributor& c, const SharedSeries& s) {
    return io::csv_row_key(id_of(c), s->series().meta());
  };
  return std::ranges::any_of(a.series, [&](const SharedSeries& x) {
    return std::ranges::any_of(b.series, [&](const SharedSeries& y) {
      return key(a, x) == key(b, y);
    });
  });
}

/// Two members of one id whose rows would not be told apart: in CSV, those
/// with one row key (io::format_csv's precondition); in a format of one
/// table, any.
Problem duplicate_station(DataFormat format,
                          std::span<const Contributor> contributors) {
  for (auto b = contributors.begin(); b != contributors.end(); ++b) {
    const auto a =
        std::ranges::find_if(contributors.begin(), b, [&](const auto& c) {
          return id_of(c) == id_of(*b) and
                 (format != DataFormat::csv or share_csv_rows(c, *b));
        });
    if (a == b) {
      continue;
    }
    // Both have one: those without are the Details chart's, whose ids differ
    // (stations_of).
    const std::optional<CompareSlot> first = a->slot;
    const std::optional<CompareSlot> second = b->slot;
    if (first and second) {
      return DuplicateStation{
          .station = id_of(*b), .first = *first, .second = *second};
    }
  }
  return std::nullopt;
}

Problem no_position(DataFormat format,
                    std::span<const Contributor> contributors) {
  const auto lost = std::ranges::find_if(
      contributors,
      [](const Contributor& c) { return not c.station.place().has_value(); });
  if (format == DataFormat::csv or lost == contributors.end()) {
    return std::nullopt;
  }
  return NoPosition{.station = id_of(*lost)};
}

Problem duplicate_quantity(std::span<const Contributor> contributors) {
  // Of a station's columns, each of a token of its own, all are kept.
  const auto rule = [](const io::TableRepresentatives& of_station,
                       const io::TableColumn& later) {
    return io::duplicate_quantity(of_station.columns(), later);
  };
  for (const Contributor& c : contributors) {
    if (Problem found = first_refused(columns_of({&c, 1}), rule)) {
      return found;
    }
  }
  return std::nullopt;
}

Problem imeds_series_per_station(std::span<const Contributor> contributors) {
  const auto several = std::ranges::find_if(
      contributors, [](const Contributor& c) { return c.series.size() > 1; });
  if (several == contributors.end()) {
    return std::nullopt;
  }
  return ImedsOneSeriesPerStation{.station = id_of(*several)};
}

/// By token: two quantities of one token are io::QuantityConflict's.
Problem imeds_quantities(std::span<const io::TableColumn> columns) {
  const io::TableColumn& first = columns.front();
  const auto token = [](const io::TableColumn& c) {
    return core::token(c.meta->quantity());
  };
  const auto other = std::ranges::find_if(
      columns,
      [&](const io::TableColumn& c) { return token(c) != token(first); });
  if (other == columns.end()) {
    return std::nullopt;
  }
  return ImedsOneQuantity{.station = *other->station,
                          .found = other->meta->quantity(),
                          .first_station = *first.station,
                          .expected = first.meta->quantity()};
}

/// The rules of a table of all the columns, one after the other.
Problem table_conflict(std::span<const io::TableColumn> columns) {
  return first_refused(columns, io::quantity_conflict)
      .or_else([&] { return first_refused(columns, io::datum_conflict); })
      .or_else([&] { return first_refused(columns, io::unit_conflict); });
}

/// `names` as an IMEDS file has them, in the file's order.
std::vector<std::string> written_in_imeds(
    std::span<const core::StationText> names) {
  return core::to_vector(std::views::iota(std::size_t{0}, names.size()) |
                         std::views::transform([names](std::size_t i) {
                           return io::imeds_name(names[i].view(), i);
                         }));
}

/// The stations that share their written name with another.
std::vector<bool> clashing(std::span<const core::StationText> names) {
  const std::vector<std::string> written = written_in_imeds(names);
  return core::to_vector(
      written | std::views::transform([&written](const std::string& name) {
        return std::ranges::count(written, name) > 1;
      }));
}

/// A station's name for an IMEDS file. Without a name it is its id: the
/// writer would only number it.
core::StationText imeds_name_of(const Contributor& c, bool with_id) {
  const NamedStation& station = c.station.named();
  const std::string_view id = station.id.view();
  if (station.name.empty() or with_id) {
    // Two texts of a station file make another.
    return core::StationText::make(
               station.name.empty()
                   ? std::string{id}
                   : std::format("{}_{}", station.name.view(), id))
        .value();
  }
  return station.name;
}

/// The stations' names for an IMEDS file: with the id where two of them
/// would read alike, and with it at every station where that makes a name
/// that another has ("Bay" of id 1 beside "Bay_1").
std::vector<core::StationText> imeds_names(
    std::span<const Contributor> contributors) {
  const auto named = [&contributors](const std::vector<bool>& with_id) {
    return core::to_vector(std::views::zip(contributors, with_id) |
                           std::views::transform([](const auto& station) {
                             return imeds_name_of(std::get<0>(station),
                                                  std::get<1>(station));
                           }));
  };
  const std::size_t n = contributors.size();
  std::vector<core::StationText> names =
      named(clashing(named(std::vector<bool>(n, false))));
  if (std::ranges::contains(clashing(names), true)) {
    return named(std::vector<bool>(n, true));
  }
  return names;
}

Problem imeds_one_name(std::span<const Contributor> contributors) {
  const std::vector<std::string> written =
      written_in_imeds(imeds_names(contributors));
  for (std::size_t b = 0; b < written.size(); ++b) {
    const auto a = static_cast<std::size_t>(
        std::ranges::find(written, written[b]) - written.begin());
    if (a != b) {
      return ImedsOneName{.name = written[b],
                          .first = id_of(contributors[a]),
                          .second = id_of(contributors[b])};
    }
  }
  return std::nullopt;
}

/// A time that the format cannot hold. The times of a series increase, so
/// its ends stand for all of them.
Problem time_refused(DataFormat format,
                     std::span<const Contributor> contributors,
                     const Samples& wanted) {
  const auto outside = [](const std::optional<TimeSpan>& ends, auto holds) {
    return ends and not(holds(ends->first) and holds(ends->last));
  };
  const Samples every{.extent = wanted.extent, .values_only = false};
  const auto series_refused = [&](const SharedSeries& s) {
    return outside(ends_of(*s, every), core::in_file_range) or
           (format == DataFormat::imeds and
            outside(ends_of(*s, wanted), io::imeds_holds));
  };
  const auto refused =
      std::ranges::find_if(contributors, [&](const Contributor& c) {
        return std::ranges::any_of(c.series, series_refused);
      });
  if (refused == contributors.end()) {
    return std::nullopt;
  }
  return io::FormatError{.code = io::FormatErrc::time_out_of_range,
                         .subject = std::string{id_of(*refused).view()}};
}

/// What the format's writer says of the columns' metadata.
Problem schema_refused(DataFormat format,
                       std::span<const io::TableColumn> columns) {
  const auto refused =
      [](const std::expected<void, io::FormatError>& checked) -> Problem {
    return checked ? std::nullopt : Problem{checked.error()};
  };
  switch (format) {
    case DataFormat::csv:
      return std::nullopt;
    case DataFormat::imeds:
      return refused(io::check_imeds_schema(*columns.front().meta));
    case DataFormat::station_netcdf:
      break;
  }
  return refused(io::check_station_netcdf_schema(io::table_schema(columns)));
}

/// The first problem, in ExportProblem's order. Precondition: a contributor.
Problem problem_of(DataFormat format, std::span<const Contributor> contributors,
                   const Samples& wanted) {
  const std::vector<io::TableColumn> columns = columns_of(contributors);
  const bool imeds = format == DataFormat::imeds;
  return duplicate_station(format, contributors)
      .or_else([&] { return no_position(format, contributors); })
      .or_else([&] { return duplicate_quantity(contributors); })
      .or_else([&] {
        return imeds ? imeds_series_per_station(contributors) : std::nullopt;
      })
      .or_else([&] { return imeds ? imeds_quantities(columns) : std::nullopt; })
      .or_else([&] {
        return format == DataFormat::csv ? std::nullopt
                                         : table_conflict(columns);
      })
      .or_else(
          [&] { return imeds ? imeds_one_name(contributors) : std::nullopt; })
      .or_else([&] { return schema_refused(format, columns); })
      .or_else([&] { return time_refused(format, contributors, wanted); });
}

// ---- The tables ----

PlannedStation planned_station(const ExportStation& station,
                               std::vector<SharedSeries> series) {
  return {.station = station.named(),
          .place = station.place(),
          .source = station.source(),
          .series = std::move(series)};
}

PlannedTable one_table(std::span<const Contributor> contributors) {
  return core::to_vector(contributors |
                         std::views::transform([](const Contributor& c) {
                           return planned_station(c.station, c.series);
                         }));
}

PlannedTable imeds_table(std::span<const Contributor> contributors) {
  PlannedTable table = one_table(contributors);
  std::vector<core::StationText> names = imeds_names(contributors);
  for (auto&& [station, name] : std::views::zip(table, names)) {
    station.station.name = std::move(name);
  }
  return table;
}

/// What the rows of one CSV table have in common, so that io::assemble can
/// make it: the values, where io::CsvRowKey has them as text. Two generic
/// quantities of one token have two tables, though their rows read alike.
/// Datum tokens, not a chart's AxisDatum: each row names its own station, so
/// STND is true of two.
struct ExportColumnKey {
  core::QuantityId quantity;
  /// A generic quantity's: it is what its label says (io::QuantityConflict).
  /// Empty for a registry quantity, whose series can have several.
  std::string label;
  std::optional<core::Unit> unit;
  std::optional<core::VerticalDatum> datum;
  friend bool operator==(const ExportColumnKey&,
                         const ExportColumnKey&) = default;
};

ExportColumnKey key_of(const core::SeriesMeta& meta) {
  const bool generic =
      std::holds_alternative<core::GenericQuantity>(meta.quantity());
  return {.quantity = meta.quantity(),
          .label = std::string{generic ? meta.label() : std::string_view{}},
          .unit = meta.unit(),
          .datum = meta.datum()};
}

/// One table per key, in the order the keys are first met. A station is in a
/// table once: duplicate_quantity has ruled out a second series of its key at
/// a member, and duplicate_station a second member.
std::vector<PlannedTable> table_per_key(
    std::span<const Contributor> contributors) {
  std::vector<ExportColumnKey> keys;
  std::vector<PlannedTable> tables;
  for (const Contributor& c : contributors) {
    for (const SharedSeries& s : c.series) {
      ExportColumnKey key = key_of(s->series().meta());
      const auto k =
          static_cast<std::size_t>(std::ranges::find(keys, key) - keys.begin());
      if (k == keys.size()) {
        keys.push_back(std::move(key));
        tables.emplace_back();
      }
      tables[k].push_back(planned_station(c.station, {s}));
    }
  }
  return tables;
}

/// The set's stations are in slots; those of Details are not.
bool is_compare(std::span<const Contributor> contributors) {
  return contributors.front().slot.has_value();
}

/// The name of a series without its chart: "Water level". A chart calls it
/// "Observed", which says nothing in a file or beside its name.
std::string name_alone(const ShownSeries& shown) {
  const bool named_by_role = shown.role() == SeriesRole::observed or
                             shown.role() == SeriesRole::predicted;
  return named_by_role ? quantity_title(shown.series().meta())
                       : series_label(shown);
}

/// The series of `contributors` that the user shifted, or stated something of.
std::vector<AlteredSeries> altered_of(
    std::span<const Contributor> contributors) {
  const AlteredOf in_details = contributors.size() > 1
                                   ? AlteredOf{OneOfSeveral{}}
                                   : AlteredOf{OnlyStation{}};
  std::vector<AlteredSeries> altered;
  // A loop: a station's series each, some of them left out.
  for (const Contributor& c : contributors) {
    std::ranges::transform(
        c.series | std::views::filter([](const SharedSeries& s) {
          return not s->note().empty();
        }),
        std::back_inserter(altered), [&](const SharedSeries& s) {
          return AlteredSeries{.of = c.slot ? AlteredOf{*c.slot} : in_details,
                               .station = c.station.named(),
                               .series = name_alone(*s),
                               .note = s->note()};
        });
  }
  return altered;
}

/// "8761305 (Shell Beach), Water level: raised 0.12 m; unit m stated by the
/// user".
std::string comment_line(const AlteredSeries& altered) {
  std::string line{altered.station.id.view()};
  if (not altered.station.name.empty()) {
    line += std::format(" ({})", altered.station.name.view());
  }
  line += std::format(", {}: {}", altered.series, altered.note.moved);
  if (not altered.note.moved.empty() and not altered.note.stated.empty()) {
    line += "; ";
  }
  return line + altered.note.stated;
}

/// StationNetcdfTable::comment. Names have no bound, an attribute of ours has:
/// of what would not fit, only the number is told.
std::optional<std::string> comment_of(std::span<const AlteredSeries> altered) {
  constexpr std::size_t room = io::StationNcWriteOptions::max_option_bytes - 64;
  std::string comment;
  // A loop: it stops at the first line without room.
  for (std::size_t i = 0; i < altered.size(); ++i) {
    const std::string line = comment_line(altered[i]);
    if (comment.size() + line.size() + 1 > room) {
      comment +=
          comment.empty()
              ? std::format("{} series changed by the user", altered.size())
              : std::format("\nand {} more series changed by the user",
                            altered.size() - i);
      break;
    }
    comment += comment.empty() ? "" : "\n";
    comment += line;
  }
  return comment.empty() ? std::nullopt : std::optional{std::move(comment)};
}

DataPlan::Tables tables_of(DataFormat format,
                           std::span<const Contributor> contributors) {
  switch (format) {
    case DataFormat::csv:
      return CsvPlan{contributors.size() > 1 or is_compare(contributors)
                         ? table_per_key(contributors)
                         : std::vector<PlannedTable>{one_table(contributors)}};
    case DataFormat::imeds:
      return ImedsPlan{imeds_table(contributors)};
    case DataFormat::station_netcdf:
      break;
  }
  return StationNetcdfPlan{.table = one_table(contributors),
                           .comment = comment_of(altered_of(contributors))};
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
  // No-break space, soft hyphen, Arabic letter mark, Mongolian vowel
  // separator, Hangul filler, byte order mark.
  constexpr std::u32string_view unseen =
      U"\u00A0\u00AD\u061C\u180E\u3164\uFEFF";
  const auto within = [c](char32_t lo, char32_t hi) {
    return c >= lo and c <= hi;
  };
  return within(0x00, 0x1F) or within(0x7F, 0x9F) or   // controls
         refused.contains(c) or unseen.contains(c) or  //
         within(0x200B, 0x200F) or                     // zero width, marks
         within(0x2028, 0x202E) or                     // breaks, overrides
         within(0x2060, 0x206F) or                     // invisible, isolates
         within(0xFFF9, 0xFFFF) or                     // specials
         within(0xE0000, 0xE007F);                     // tags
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

/// An id of P that name_part changes would need something to tell it from
/// another, as a project station has its number. These have none: their
/// grammars (core::provider) are letters, digits and '-', and none is near 64
/// bytes.
template <core::Provider P>
std::string catalog_stem(const core::StationId<P>& id) {
  static_assert(
      core::listed_in<
          P, core::TypeList<core::provider::Coops, core::provider::Usgs,
                            core::provider::Ndbc>>,
      "can name_part change an id of this network?");
  return std::format("{}-{}", core::to_token(P::source),
                     name_part(id.value()).text);
}

std::string project_stem(const ProjectStationRef& ref,
                         const NamedStation& station) {
  const NamePart name = name_part(station.name.view());
  const NamePart id = name_part(station.id.view());
  std::string stem = "project";
  if (not name.text.empty()) {
    stem += '-' + name.text;
  }
  if (station.id.view() != station.name.view() and not id.text.empty()) {
    stem += '-' + id.text;
  }
  if (name.changed or id.changed) {
    stem += std::format("-n{}", std::uint64_t{ref.station} + 1);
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
  return std::format("{:04}{:02}{:02}", int{day.year()}, unsigned{day.month()},
                     unsigned{day.day()});
}

/// What a file's name says of a series of `role`; "" for what anyone would
/// expect in it.
std::string_view role_in_name(SeriesRole role) {
  switch (role) {
    case SeriesRole::predicted:
      return "-predicted";
    case SeriesRole::residual:
      return "-residual";
    case SeriesRole::model_minus_observed:
      return "-model-minus-observed";
    case SeriesRole::observed:
    case SeriesRole::model:
    case SeriesRole::other:
      break;
  }
  return "";
}

/// What a file's name says of its series, when it says the same of all of them;
/// else "". By what the file holds and not by the measure: a chart of
/// observations can have nothing but stand-ins. Precondition: a contributor.
std::string_view part_in_name(std::span<const Contributor> contributors) {
  const std::string_view part =
      role_in_name(contributors.front().series.front()->role());
  const bool same = std::ranges::all_of(
      contributors | std::views::transform(&Contributor::series) |
          std::views::join,
      [part](const SharedSeries& s) {
        return role_in_name(s->role()) == part;
      });
  return same ? part : "";
}

/// ExportPlan::file_name. Precondition: a contributor.
std::string proposed_name(std::span<const Contributor> contributors,
                          const std::optional<TimeSpan>& ends,
                          std::string_view extension) {
  std::string name =
      is_compare(contributors)
          ? std::format("compare-{}-station{}", contributors.size(),
                        contributors.size() == 1 ? "" : "s")
          : file_stem(contributors.front().station);
  name += part_in_name(contributors);
  const auto first =
      ends.and_then([](TimeSpan e) { return day_text(e.first); });
  const auto last = ends.and_then([](TimeSpan e) { return day_text(e.last); });
  if (first and last) {
    name += std::format("-{}-{}", *first, *last);
  }
  return std::format("{}.{}", name, extension);
}

/// The first and last sample that will be written.
std::optional<TimeSpan> ends_of(std::span<const Contributor> contributors,
                                const Samples& wanted) {
  // Station by station, not over views::join: GCC 14 at -O3 takes its inner
  // iterator for maybe uninitialized (a false alarm).
  const auto joined = [](auto ends) {
    return std::ranges::fold_left(
        std::move(ends), std::optional<TimeSpan>{},
        [](const auto& a, const auto& b) { return join(a, b); });
  };
  const auto ends_of_station = [&](const Contributor& c) {
    return joined(c.series |
                  std::views::transform([&wanted](const SharedSeries& s) {
                    return ends_of(*s, wanted);
                  }));
  };
  return joined(contributors | std::views::transform(ends_of_station));
}

/// The members of an image, all with a line somewhere, that have no value in
/// its window; none for the stations of Details.
std::vector<NamedMember> out_of(core::TimeRange window,
                                std::span<const Contributor> contributors) {
  const Samples in_window{.extent = window, .values_only = true};
  return core::filter_map(contributors, [&in_window](const Contributor& c) {
    return c.slot.and_then([&](CompareSlot slot) {
      const bool seen =
          std::ranges::any_of(c.series, [&in_window](const SharedSeries& s) {
            return ends_of(*s, in_window).has_value();
          });
      return seen ? std::nullopt
                  : std::optional{NamedMember{.slot = slot,
                                              .station = c.station.named()}};
    });
  });
}

/// What `chosen` tells of its members and series.
MemberNotes notes_of(Selection chosen, std::vector<NamedMember> out_of_view) {
  // Before the members are moved from.
  std::vector<AlteredSeries> altered = altered_of(chosen.contributors);
  return {.skipped = std::move(chosen.skipped),
          .stand_ins = std::move(chosen.stand_ins),
          .out_of_view = std::move(out_of_view),
          .computed = std::move(chosen.computed),
          .altered = std::move(altered)};
}

}  // namespace

namespace detail {

/// The one maker of plans; it is called only once nothing is refused.
struct ExportPlanner {
  static std::expected<ExportPlan, ExportProblem> data(DataFormat format,
                                                       Selection chosen,
                                                       const Samples& wanted) {
    const std::span<const Contributor> contributors = chosen.contributors;
    if (Problem problem = problem_of(format, contributors, wanted)) {
      return std::unexpected{*std::move(problem)};
    }
    const auto* const only = std::get_if<core::TimeRange>(&wanted.extent);
    DataPlan plan{tables_of(format, contributors),
                  only != nullptr ? Window{*only} : std::nullopt};
    std::string name = proposed_name(
        contributors, ends_of(contributors, wanted), extension(format));
    return ExportPlan{std::move(plan), notes_of(std::move(chosen), {}),
                      std::move(name)};
  }

  static std::expected<ExportPlan, ExportProblem> image(ImageFormat format,
                                                        Selection chosen,
                                                        const Window& window) {
    if (not window) {
      return std::unexpected{
          NothingToExport{.why = NothingReason::no_window,
                          .skipped = std::move(chosen.skipped)}};
    }
    const TimeSpan ends{.first = window->begin(),
                        .last = window->end() - core::Time::duration{1}};
    std::string name =
        proposed_name(chosen.contributors, ends, extension(format));
    std::vector<NamedMember> unseen = out_of(*window, chosen.contributors);
    return ExportPlan{ImagePlan{format, *window},
                      notes_of(std::move(chosen), std::move(unseen)),
                      std::move(name)};
  }
};

}  // namespace detail

namespace {

/// What `wanted` gets of `chart`, with a contributor, or why it gets nothing.
template <class Snapshot>
std::expected<Selection, ExportProblem> selected(const Snapshot& chart,
                                                 const Wanted& wanted) {
  Selection chosen = select(chart, wanted);
  if (chosen.contributors.empty()) {
    const NothingReason why = nothing_reason(chosen, wanted, hidden_in(chart));
    return std::unexpected{
        NothingToExport{.why = why, .skipped = std::move(chosen.skipped)}};
  }
  return chosen;
}

template <class Snapshot>
std::expected<ExportPlan, ExportProblem> plan_of(const DataExport& request,
                                                 const Snapshot& chart) {
  const Samples samples = samples_of(request, chart);
  return selected(chart, {.series = request.series,
                          .samples = samples,
                          .stand_ins = request.format != DataFormat::imeds,
                          .computed = false,
                          .components = request.format != DataFormat::imeds})
      .and_then([&](Selection chosen) {
        return detail::ExportPlanner::data(request.format, std::move(chosen),
                                           samples);
      });
}

template <class Snapshot>
std::expected<ExportPlan, ExportProblem> plan_of(const ImageExport& request,
                                                 const Snapshot& chart) {
  return selected(chart, {.series = SeriesChoice::shown,
                          .samples = drawn_samples(chart),
                          .stand_ins = true,
                          .computed = true,
                          .components = false})
      .and_then([&](Selection chosen) {
        return detail::ExportPlanner::image(request.format, std::move(chosen),
                                            chart.window);
      });
}

}  // namespace

std::expected<ExportPlan, ExportProblem> plan_export(
    const ExportRequest& request, const ExportSnapshot& snapshot) {
  return std::visit([](const auto& asked,
                       const auto& chart) { return plan_of(asked, chart); },
                    request, snapshot);
}

namespace {

core::FileStation file_station(const PlannedStation& planned) {
  // Only CSV, which writes no position, plans a station without one
  // (prepare_export asserts it).
  static constexpr core::Location unwritten =
      core::Location::make({.lat = 0.0, .lon = 0.0}).value();
  const StationPlace place = planned.place.value_or(
      StationPlace{.location = unwritten, .native = std::nullopt});
  return {.id = planned.station.id,
          .name = planned.station.name,
          .location = place.location,
          .native = place.native,
          .source = planned.source};
}

core::StationTable assembled(const PlannedTable& planned, const Window& only) {
  assert(not planned.empty());  // a moved-from plan
  auto stations = core::to_vector(
      planned | std::views::transform([&only](const PlannedStation& p) {
        return io::StationColumns{
            .station = file_station(p),
            .columns = core::to_vector(
                p.series |
                std::views::transform([&only](const SharedSeries& s) {
                  return only ? core::slice(s->series(), *only) : s->series();
                }))};
      }));
  // problem_of has asked every rule of assemble.
  return io::assemble(std::move(stations)).value().table;
}

}  // namespace

PreparedExport prepare_export(const DataPlan& plan) {
  // plan_export refuses these with NoPosition: no file gets the stand-in.
  [[maybe_unused]] const auto placed = [](const PlannedTable& planned) {
    return std::ranges::all_of(
        planned, [](const PlannedStation& p) { return p.place.has_value(); });
  };
  const auto prepared = [&plan](const PlannedTable& planned) {
    return assembled(planned, plan.only());
  };
  return std::visit(
      core::Overloaded{[&](const CsvPlan& csv) -> PreparedExport {
                         assert(not csv.tables.empty());  // a moved-from plan
                         return CsvTables{core::to_vector(
                             csv.tables | std::views::transform(prepared))};
                       },
                       [&](const ImedsPlan& imeds) -> PreparedExport {
                         assert(placed(imeds.table));
                         return ImedsTable{prepared(imeds.table)};
                       },
                       [&](const StationNetcdfPlan& netcdf) -> PreparedExport {
                         assert(placed(netcdf.table));
                         return StationNetcdfTable{
                             .table = prepared(netcdf.table),
                             .comment = netcdf.comment};
                       }},
      plan.tables());
}

std::string file_stem(const ExportStation& station) {
  return std::visit(
      core::Overloaded{[]<core::Provider P>(const CatalogRef<P>& ref) {
                         return catalog_stem(ref.id);
                       },
                       [&station](const ProjectStationRef& ref) {
                         return project_stem(ref, station.named());
                       }},
      station.ref());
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

std::string layer_file_name(std::string_view what, const NamedLayer& layer,
                            std::string_view extension) {
  // Not a path's: a file may be named with bytes that make none.
  const std::size_t dot = layer.file.rfind('.');
  const std::string_view suffix = dot == std::string_view::npos or dot == 0
                                      ? std::string_view{}
                                      : layer.file.substr(dot);
  const std::string_view name =
      layer.name.ends_with(suffix)
          ? layer.name.substr(0, layer.name.size() - suffix.size())
          : layer.name;
  const std::string part = name_part(name).text;
  return std::format("{}{}{}.{}", what, part.empty() ? "" : "-", part,
                     extension);
}

}  // namespace mov::view
