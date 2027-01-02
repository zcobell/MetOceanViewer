// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a session can hold (docs/session-format.md, "Limits").

#include "mov/io/session.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "axis_pool.hpp"
#include "json_blocks.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/finite.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/error.hpp"
#include "session_text.hpp"

namespace mov::io {

namespace {

namespace limits = session_limits;
namespace words = detail::session;
using core::LengthUnit;
using detail::Checked;

[[nodiscard]] Checked refuse(FormatErrc code, std::string_view subject,
                             std::optional<std::size_t> index = std::nullopt) {
  return std::unexpected{
      detail::format_error(code, std::string{subject}, std::nullopt, index)};
}

[[nodiscard]] Checked require(bool holds, FormatErrc code,
                              std::string_view subject) {
  return holds ? Checked{} : refuse(code, subject);
}

[[nodiscard]] Checked within(std::uint64_t count, std::uint64_t limit,
                             std::string_view subject) {
  return require(count <= limit, FormatErrc::over_limit, subject);
}

// `check` of each item, up to the first that fails; its failure says which.
template <std::ranges::input_range R, class Check>
[[nodiscard]] Checked each(const R& items, Check check) {
  // A loop with a word: the first failure ends it, and is the result.
  for (std::size_t i = 0; const auto& item : items) {
    if (Checked ok = std::invoke(check, item); not ok) {
      if (not ok.error().index) {
        ok.error().index = i;
      }
      return ok;
    }
    ++i;
  }
  return {};
}

[[nodiscard]] Checked check_text(std::string_view text,
                                 std::string_view subject) {
  return within(text.size(), limits::string_bytes, subject).and_then([&] {
    return require(detail::is_station_text(text), FormatErrc::bad_encoding,
                   subject);
  });
}

[[nodiscard]] Checked check_time(core::Time t, std::string_view subject) {
  return require(core::in_file_range(t), FormatErrc::time_out_of_range,
                 subject);
}

[[nodiscard]] Checked check_range(const core::TimeRange& range,
                                  std::string_view subject) {
  return check_time(range.begin(), subject).and_then([&] {
    return check_time(range.end(), subject);
  });
}

[[nodiscard]] Checked check_range(const core::QueryRange& range,
                                  std::string_view subject) {
  if (const auto* const between = std::get_if<core::Between>(&range)) {
    return check_range(between->range, subject);
  }
  return require(
      std::get<core::Latest>(range).span.duration() <= limits::time_shift,
      FormatErrc::time_out_of_range, subject);
}

[[nodiscard]] Checked check_number(double value, std::string_view subject) {
  return require(std::isfinite(value), FormatErrc::bad_option, subject);
}

// A quantity that is not in the registry must be read back as itself.
[[nodiscard]] Checked check_quantity(const core::QuantityId& quantity) {
  const auto* const generic = std::get_if<core::GenericQuantity>(&quantity);
  if (generic == nullptr) {
    return {};
  }
  return check_text(generic->standard_name(), "standard name")
      .and_then([generic] {
        return within(generic->token().size(), limits::string_bytes,
                      "quantity");
      })
      .and_then([generic] {
        const auto read = core::GenericQuantity::parse(
            {.token = std::string{generic->token()},
             .standard_name = std::string{generic->standard_name()}});
        return require(read.has_value() and *read == *generic,
                       FormatErrc::bad_option, "quantity");
      });
}

[[nodiscard]] Checked check_unit(const std::optional<core::Unit>& unit) {
  return unit ? check_text(core::udunits(*unit), "unit").and_then([&unit] {
    return detail::check_unit(*unit, "unit");
  })
              : Checked{};
}

[[nodiscard]] Checked check_meta(const core::SeriesMeta& meta) {
  return check_quantity(meta.quantity())
      .and_then([&meta] { return check_text(meta.label(), "label"); })
      .and_then([&meta] { return check_unit(meta.unit()); });
}

[[nodiscard]] Checked check_axis(std::span<const core::Time> times) {
  return within(times.size(), limits::values, "values")
      .and_then([times] {
        return times.empty() ? Checked{}
                             : check_time(times.front(), "axis").and_then([&] {
                                 return check_time(times.back(), "axis");
                               });
      })
      .and_then([times] {
        return within(words::run_count(times), limits::axis_runs, "axis runs");
      });
}

// ---- layers --------------------------------------------------------------

// Whether the settings are those of a layer with this table: a reader makes
// them for the table that it read.
[[nodiscard]] Checked check_settings(const SessionStations& layer) {
  const auto unit_of = [](const core::ColumnSettings& column) {
    return check_unit(column.stated.unit);
  };
  return each(layer.settings.columns(), unit_of).and_then([&layer] {
    return core::SeriesSettings::make(layer.table->schema(),
                                      layer.settings.fields())
        .transform([](const core::SeriesSettings& /*as they are*/) {})
        .transform_error([](const core::SettingsError& error) {
          return FormatError{
              .code = FormatErrc::bad_option,
              .subject = "settings",
              .index = error.column.transform(&core::ColumnIndex::value)};
        });
  });
}

[[nodiscard]] Checked check_station(const core::FileStation& station) {
  return check_text(station.id.view(), "station id").and_then([&station] {
    return check_text(station.name.view(), "station name");
  });
}

// Each axis once, however many stations have it; a failure names the first.
[[nodiscard]] Checked check_axes(const core::StationTable& table) {
  return each(table.axes(), check_axis)
      .transform_error([&table](FormatError error) {
        const auto stations = table.stations();
        const auto first = std::ranges::find(
            stations, error.index.value_or(0),
            [&table](core::StationIndex i) { return table.axis_of(i); });
        error.index = (*first).value();
        return error;
      });
}

[[nodiscard]] Checked check_data(const SessionStations& layer) {
  const core::StationTable& table = *layer.table;
  return require(not layer.kind or
                     std::ranges::contains(words::station_kinds, *layer.kind),
                 FormatErrc::bad_option, "kind")
      .and_then(
          [&] { return within(table.size(), limits::stations, "stations"); })
      .and_then([&table] {
        return within(table.schema().size(), limits::columns, "columns");
      })
      .and_then([&] {
        return require(not table.schema().empty(), FormatErrc::bad_option,
                       "columns");
      })
      .and_then([&table] { return each(table.schema(), check_meta); })
      .and_then([&layer] { return check_settings(layer); })
      .and_then([&table] {
        return each(table.stations(), [&table](core::StationIndex i) {
          return check_station(table.station(i));
        });
      })
      .and_then([&table] { return check_axes(table); });
}

[[nodiscard]] bool can_be_read(const core::HighWaterMark& mark) {
  const auto in_range = [](core::Length height) {
    return core::checked_elevation(height.as(LengthUnit::meter),
                                   LengthUnit::meter)
        .has_value();
  };
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  return in_range(mark.ground) and in_range(mark.observed) and
         (wet == nullptr or in_range(wet->elevation));
}

[[nodiscard]] Checked check_data(const SessionMarks& layer) {
  return within(layer.marks->size(), limits::marks, "marks").and_then([&] {
    return require(std::ranges::all_of(*layer.marks, can_be_read),
                   FormatErrc::bad_option, "marks");
  });
}

[[nodiscard]] Checked check_layer(const SessionLayer& layer) {
  return check_text(layer.name.view(), "layer name")
      .and_then([&] { return check_text(layer.source.view(), "source"); })
      .and_then([&] {
        return require(words::is_file_name(layer.source.view()),
                       FormatErrc::bad_option, "source");
      })
      .and_then([&] {
        return std::visit([](const auto& data) { return check_data(data); },
                          layer.data);
      });
}

// ---- what refers to layers -----------------------------------------------

// The layers, to check the places that are named.
class Places {
 public:
  explicit Places(std::span<const SessionLayer> layers) : layers_{layers} {}

  [[nodiscard]] Checked check(const LayerStation& place) const {
    const auto* const layer = data_of<SessionStations>(place.layer);
    return require(
        layer != nullptr and place.station.value() < layer->table->size(),
        FormatErrc::bad_option, "station");
  }
  [[nodiscard]] Checked check(const LayerMark& place) const {
    const auto* const layer = data_of<SessionMarks>(place.layer);
    return require(layer != nullptr and place.mark < layer->marks->size(),
                   FormatErrc::bad_option, "mark");
  }
  [[nodiscard]] Checked check(const SessionStation& station) const {
    const auto* const place = std::get_if<LayerStation>(&station);
    return place == nullptr ? Checked{} : check(*place);
  }
  [[nodiscard]] Checked check(const StationPick& station) const {
    const auto* const place = std::get_if<LayerStation>(&station);
    return place == nullptr ? Checked{} : check(*place);
  }
  // What may be the partner of `station`: what was observed.
  [[nodiscard]] Checked check_partner(const SessionStation& partner,
                                      const LayerStation& station) const {
    return check(partner).and_then([&] {
      const auto* const place = std::get_if<LayerStation>(&partner);
      const auto* const layer =
          place != nullptr ? data_of<SessionStations>(place->layer) : nullptr;
      return require(layer == nullptr or (*place != station and
                                          layer->role != SessionRole::model),
                     FormatErrc::bad_option, "pair");
    });
  }
  [[nodiscard]] Checked check_run(LayerIndex layer) const {
    const auto* const stations = data_of<SessionStations>(layer);
    return require(stations != nullptr and stations->role == SessionRole::model,
                   FormatErrc::bad_option, "run");
  }
  [[nodiscard]] Checked check(const SessionMeasure& measure) const {
    return std::visit(
        core::Overloaded{[](SeriesMeasure /*measure*/) { return Checked{}; },
                         [this](const auto& model) {
                           return require(
                               data_of<SessionStations>(model.layer) != nullptr,
                               FormatErrc::bad_option, "measure");
                         }},
        measure);
  }

 private:
  template <class Data>
  [[nodiscard]] const Data* data_of(LayerIndex layer) const {
    return layer.value() < layers_.size()
               ? std::get_if<Data>(&layers_[layer.value()].data)
               : nullptr;
  }

  std::span<const SessionLayer> layers_;
};

[[nodiscard]] Checked check_pairing(const SessionPairing& pairing,
                                    const Places& places) {
  const std::int32_t tolerance = pairing.tolerance.value_or(1);
  return require(tolerance >= 1 and tolerance <= limits::tolerance,
                 FormatErrc::bad_option, "tolerance")
      .and_then([&] {
        return within(pairing.manual.size(), limits::manual_pairs, "pairs");
      })
      .and_then([&] {
        return each(pairing.manual, [&places](const auto& pair) {
          const auto& [station, with] = pair;
          return places.check(station).and_then([&] {
            return with ? places.check_partner(*with, station) : Checked{};
          });
        });
      })
      .and_then([&] {
        return each(pairing.against_tide, [&places](LayerIndex layer) {
          return places.check_run(layer);
        });
      });
}

[[nodiscard]] Checked check_compare(const SessionCompare& compare,
                                    const Places& places) {
  return check_range(compare.range, "compare range")
      .and_then([&] { return places.check(compare.measure); })
      .and_then([&] {
        return each(compare.members,
                    [&places](const std::optional<ComparedStation>& member) {
                      return member ? places.check(member->station) : Checked{};
                    });
      })
      .and_then([&] {
        const bool is_any = std::ranges::any_of(
            compare.members, [](const auto& m) { return m.has_value(); });
        return require(is_any and not words::is_station_twice(compare.members),
                       FormatErrc::bad_option, "members");
      });
}

[[nodiscard]] Checked check_look(const CompareLook& look,
                                 const SessionCompare& compare) {
  const auto is_taken = [&compare](std::size_t slot) {
    return slot < SessionCompare::slots and
           compare.members.at(slot).has_value();
  };
  return (look.at ? check_range(*look.at, "compare range").and_then([&] {
           return require(
               core::ResolvedRange::make(compare.range, *look.at).has_value(),
               FormatErrc::bad_option, "compare range");
         })
                  : Checked{})
      .and_then([&] {
        return require(not look.highlighted or is_taken(*look.highlighted),
                       FormatErrc::bad_option, "highlighted");
      });
}

[[nodiscard]] Checked check_view(const SessionView& view,
                                 const SessionWork& work,
                                 const Places& places) {
  return check_number(view.camera.zoom, "zoom")
      .and_then([&] {
        return view.range ? check_range(*view.range, "range") : Checked{};
      })
      .and_then([&] {
        return view.selected
                   ? std::visit(
                         [&places](const auto& of) { return places.check(of); },
                         *view.selected)
                   : Checked{};
      })
      .and_then([&] {
        return view.window ? check_range(*view.window, "window") : Checked{};
      })
      .and_then([&] {
        return require(view.compare.has_value() == work.compare.has_value(),
                       FormatErrc::bad_option, "compare");
      })
      .and_then([&] {
        return view.compare ? check_look(*view.compare, *work.compare)
                            : Checked{};
      });
}

// ---- answers -------------------------------------------------------------

[[nodiscard]] Checked check_site(const core::usgs::SeriesSet& site) {
  return within(site.size(), limits::site_series, "site series").and_then([&] {
    return detail::check_usgs_series(site, "site series");
  });
}

[[nodiscard]] Checked check_answer(const SessionAnswer& answer) {
  return check_range(answer.range.range(), "answer range")
      .and_then([&] { return check_range(answer.range.at(), "answer range"); })
      .and_then([&] { return check_time(answer.fetched, "fetched"); })
      .and_then([&] { return check_text(answer.name.view(), "station name"); })
      .and_then([&] {
        return within(answer.series.size(), limits::columns, "columns");
      })
      .and_then([&] {
        const auto* const usgs = std::get_if<UsgsAnswer>(&answer.station);
        return usgs != nullptr ? check_site(usgs->site) : Checked{};
      })
      .and_then([&] {
        return each(answer.series, [](const AnswerSeries& s) {
          return check_meta(s.series->meta()).and_then([&s] {
            return check_axis(s.series->times());
          });
        });
      });
}

// ---- memory --------------------------------------------------------------

// Both what the data take and, with the text of the answers, what is kept.
[[nodiscard]] Checked check_memory(const SessionFile& session) {
  const auto texts = core::to_vector(
      session.answers | std::views::transform(words::answer_line_size));
  return each(texts,
              [](std::uint64_t size) {
                return within(size, limits::line_bytes, "answer line");
              })
      .and_then([&] {
        const std::uint64_t text = std::reduce(texts.begin(), texts.end());
        return within(words::data_load(session) + text, limits::memory_bytes,
                      "memory");
      });
}

[[nodiscard]] std::uint64_t axis_load(std::size_t times) noexcept {
  return words::axis_bytes + (words::time_bytes * std::uint64_t{times});
}

[[nodiscard]] std::uint64_t load_of(const SessionLayer& layer) {
  return std::visit(
      core::Overloaded{
          [](const SessionStations& s) { return session_load(*s.table); },
          [](const SessionMarks& m) { return session_load(*m.marks); }},
      layer.data);
}

[[nodiscard]] std::uint64_t load_of(const SessionAnswer& answer) {
  return std::transform_reduce(
      answer.series.begin(), answer.series.end(), std::uint64_t{0}, std::plus{},
      [](const AnswerSeries& s) { return session_load(*s.series); });
}

}  // namespace

std::uint64_t detail::session::data_load(const SessionFile& session) {
  const auto sum_of = [](const auto& parts) {
    return std::transform_reduce(
        parts.begin(), parts.end(), std::uint64_t{0}, std::plus{},
        [](const auto& part) { return load_of(part); });
  };
  return sum_of(session.work.layers) + sum_of(session.answers);
}

SessionStation station_of(const StationPick& pick) {
  return std::visit(
      core::Overloaded{
          [](const LayerStation& place) { return SessionStation{place}; },
          [](const auto& station) { return SessionStation{station.id}; }},
      pick);
}

std::uint64_t session_load(const core::StationTable& table) {
  // The table's axes can be equal.
  detail::AxisPool pool;
  std::ranges::for_each(table.axes(),
                        [&pool](const auto& axis) { pool.add(axis); });
  const std::uint64_t axes = std::transform_reduce(
      pool.axes().begin(), pool.axes().end(), std::uint64_t{0}, std::plus{},
      [](std::span<const core::Time> axis) { return axis_load(axis.size()); });
  const std::uint64_t series =
      std::uint64_t{table.size()} * table.schema().size();
  return axes + (words::series_bytes * series) +
         (words::value_bytes * std::uint64_t{table.total_samples()});
}

std::uint64_t session_load(
    std::span<const core::HighWaterMark> marks) noexcept {
  return words::mark_bytes * std::uint64_t{marks.size()};
}

std::uint64_t session_load(const core::TimeSeries& series) noexcept {
  return axis_load(series.size()) + words::series_bytes +
         (words::value_bytes * std::uint64_t{series.size()});
}

std::expected<SessionShare, FormatError> session_share(
    const SessionLayer& layer) {
  return check_layer(layer).transform([&layer] {
    return SessionShare{.memory = load_of(layer),
                        .header = words::layer_size(layer)};
  });
}

std::expected<SessionShare, FormatError> session_share(
    const SessionAnswer& answer) {
  return check_answer(answer).and_then(
      [&answer]() -> std::expected<SessionShare, FormatError> {
        const std::uint64_t text = words::answer_line_size(answer);
        return within(text, limits::line_bytes, "answer line")
            .transform([&answer, text] {
              return SessionShare{.memory = load_of(answer) + text,
                                  .header = 0};
            });
      });
}

std::vector<SessionAnswer> take_answers_without_room(SessionFile& session) {
  std::uint64_t taken = std::transform_reduce(
      session.work.layers.begin(), session.work.layers.end(), std::uint64_t{0},
      std::plus{}, [](const SessionLayer& layer) { return load_of(layer); });
  std::vector<SessionAnswer> stay;
  std::vector<SessionAnswer> left;
  // A loop: whether one has room depends on those that have before it.
  for (SessionAnswer& answer : session.answers) {
    const auto share = session_share(answer);
    const bool has_room = share and stay.size() < limits::answers and
                          taken + share->memory <= limits::memory_bytes;
    taken += has_room ? share->memory : 0;
    (has_room ? stay : left).push_back(std::move(answer));
  }
  session.answers = std::move(stay);
  return left;
}

std::expected<void, FormatError> check_session(const SessionFile& session) {
  const SessionWork& work = session.work;
  const Places places{work.layers};
  return check_text(session.application.view(), "application")
      .and_then([&] {
        return require(detail::json_text::four_digit_year(session.saved),
                       FormatErrc::time_out_of_range, "saved");
      })
      .and_then([&] { return check_text(session.display.zone.view(), "zone"); })
      .and_then(
          [&] { return within(work.layers.size(), limits::layers, "layers"); })
      .and_then([&] { return each(work.layers, check_layer); })
      .and_then([&] {
        return within(work.types.size(), limits::shown_types, "types");
      })
      .and_then([&] {
        return each(work.types, [](const auto& type) {
          return check_text(type.first, "types");
        });
      })
      .and_then([&] { return check_pairing(work.pairing, places); })
      .and_then([&] {
        return work.compare ? check_compare(*work.compare, places) : Checked{};
      })
      .and_then([&] { return check_view(session.view, work, places); })
      .and_then([&] {
        return within(session.answers.size(), limits::answers, "answers");
      })
      .and_then([&] { return each(session.answers, check_answer); })
      .and_then([&] {
        return within(words::header_line_size(session),
                      limits::header_line_bytes, "header line");
      })
      .and_then([&] { return check_memory(session); });
}

namespace detail::session {

namespace {

// 1.1 added the datums after DTL and the networks after `user`; enumerators
// are only ever appended.
[[nodiscard]] bool is_of_1_1(core::VerticalDatum datum) noexcept {
  return datum > core::VerticalDatum::dtl;
}
[[nodiscard]] bool is_of_1_1(core::DataSource source) noexcept {
  return source > core::DataSource::user;
}

template <class T>
[[nodiscard]] bool has_of_1_1(const std::optional<T>& word) noexcept {
  return word and is_of_1_1(*word);
}

[[nodiscard]] bool uses_1_1(const core::ColumnSettings& column) {
  const auto* const shift =
      column.shift ? std::get_if<core::Rebase>(&*column.shift) : nullptr;
  return has_of_1_1(column.stated.datum) or
         (shift != nullptr and
          (is_of_1_1(shift->from) or is_of_1_1(shift->onto)));
}

[[nodiscard]] bool uses_1_1(const SessionLayer& layer) {
  const auto* const data = std::get_if<SessionStations>(&layer.data);
  return data != nullptr and
         (std::ranges::any_of(data->table->schema(),
                              [](const core::SeriesMeta& meta) {
                                return has_of_1_1(meta.datum());
                              }) or
          std::ranges::any_of(data->settings.columns(),
                              [](const core::ColumnSettings& column) {
                                return uses_1_1(column);
                              }) or
          std::ranges::any_of(
              data->table->stations(), [&](core::StationIndex i) {
                return has_of_1_1(data->table->station(i).source);
              }));
}

[[nodiscard]] bool uses_1_1(const SessionAnswer& answer) {
  return std::ranges::any_of(answer.series, [](const AnswerSeries& s) {
    return has_of_1_1(s.series->meta().datum());
  });
}

}  // namespace

unsigned minor_of(const SessionFile& session) {
  const auto is_newer = [](const auto& part) { return uses_1_1(part); };
  return std::ranges::any_of(session.work.layers, is_newer) or
                 std::ranges::any_of(session.answers, is_newer)
             ? 1
             : 0;
}

}  // namespace detail::session

}  // namespace mov::io
