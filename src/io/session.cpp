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
#include "mov/core/finite.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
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

[[nodiscard]] Checked within(std::size_t count, std::size_t limit,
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

[[nodiscard]] Checked check_length(core::Length length,
                                   std::string_view subject) {
  return check_number(length.as(LengthUnit::meter), subject);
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

[[nodiscard]] Checked check_meta(const core::SeriesMeta& meta) {
  return check_quantity(meta.quantity())
      .and_then([&meta] { return check_text(meta.label(), "label"); })
      .and_then([&meta]() -> Checked {
        if (const auto& unit = meta.unit()) {
          return check_text(core::udunits(*unit), "unit").and_then([&unit] {
            return detail::check_unit(*unit, "unit");
          });
        }
        return {};
      });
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

[[nodiscard]] Checked check_column(const SessionColumn& column) {
  const Checked unit = column.stated.unit
                           ? detail::check_unit(*column.stated.unit, "unit")
                           : Checked{};
  if (not unit) {
    return unit;
  }
  if (not column.shift) {
    return {};
  }
  return std::visit(
      core::Overloaded{
          [](const RaisedBy& s) { return check_length(s.by, "shift"); },
          [](const RebasedBy& s) { return check_length(s.by, "shift"); },
          [](const AddedTo& s) { return check_number(s.amount, "shift"); }},
      *column.shift);
}

[[nodiscard]] Checked check_station(const core::FileStation& station) {
  return check_text(station.id.view(), "station id").and_then([&station] {
    return check_text(station.name.view(), "station name");
  });
}

[[nodiscard]] Checked check_data(const SessionStations& layer) {
  const core::StationTable& table = *layer.table;
  return within(table.size(), limits::stations, "stations")
      .and_then([&table] {
        return within(table.schema().size(), limits::columns, "columns");
      })
      .and_then([&] {
        return require(not table.schema().empty() and
                           layer.columns.size() == table.schema().size(),
                       FormatErrc::bad_option, "columns");
      })
      .and_then([&layer] {
        return require(layer.time_shift >= -limits::time_shift and
                           layer.time_shift <= limits::time_shift,
                       FormatErrc::time_out_of_range, "time shift");
      })
      .and_then([&table] { return each(table.schema(), check_meta); })
      .and_then([&layer] { return each(layer.columns, check_column); })
      .and_then([&table]() -> Checked {
        // Axes that stations share are looked at once.
        const core::Time* last = nullptr;
        return each(table.stations(), [&](core::StationIndex i) -> Checked {
          const auto times = table.times(i);
          const bool seen = times.data() == last and not times.empty();
          last = times.data();
          return check_station(table.station(i)).and_then([&] {
            return seen ? Checked{} : check_axis(times);
          });
        });
      });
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
        return require(
            words::is_layer_kind(
                layer.kind, std::holds_alternative<SessionMarks>(layer.data)),
            FormatErrc::bad_option, "kind");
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
    return require(layer != nullptr and place.station < layer->table->size(),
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
  [[nodiscard]] const Data* data_of(std::size_t layer) const {
    return layer < layers_.size() ? std::get_if<Data>(&layers_[layer].data)
                                  : nullptr;
  }

  std::span<const SessionLayer> layers_;
};

[[nodiscard]] Checked check_pairing(const SessionPairing& pairing,
                                    const Places& places) {
  const double tolerance = pairing.tolerance.as(LengthUnit::meter);
  return require(std::isfinite(tolerance) and tolerance >= 0.0,
                 FormatErrc::bad_option, "tolerance")
      .and_then([&] {
        return within(pairing.manual.size(), limits::manual_pairs, "pairs");
      })
      .and_then([&] {
        return each(pairing.manual, [&places](const ManualPair& pair) {
          return places.check(pair.station).and_then([&] {
            return pair.with ? places.check(*pair.with) : Checked{};
          });
        });
      });
}

[[nodiscard]] Checked check_compare(const SessionCompare& compare,
                                    const Places& places) {
  return check_range(compare.range, "compare range")
      .and_then([&] { return check_range(compare.at, "compare range"); })
      .and_then([&] { return places.check(compare.measure); })
      .and_then([&] {
        return each(compare.members,
                    [&places](const std::optional<ComparedStation>& member) {
                      return member ? places.check(member->station) : Checked{};
                    });
      })
      .and_then([&] {
        return require(not compare.highlighted or
                           (*compare.highlighted < SessionCompare::slots and
                            compare.members.at(*compare.highlighted)),
                       FormatErrc::bad_option, "highlighted");
      });
}

[[nodiscard]] Checked check_view(const SessionView& view,
                                 const Places& places) {
  return check_number(view.camera.zoom, "zoom")
      .and_then([&] { return check_range(view.range, "range"); })
      .and_then([&] {
        return view.selected
                   ? std::visit(
                         [&places](const auto& of) { return places.check(of); },
                         *view.selected)
                   : Checked{};
      })
      .and_then([&] {
        return view.window ? check_range(*view.window, "window") : Checked{};
      });
}

// ---- answers -------------------------------------------------------------

[[nodiscard]] Checked check_answer(const SessionAnswer& answer) {
  return check_range(answer.range, "answer range")
      .and_then([&] { return check_range(answer.at, "answer range"); })
      .and_then([&] { return check_time(answer.fetched, "fetched"); })
      .and_then([&] { return check_text(answer.name.view(), "station name"); })
      .and_then([&] {
        return within(answer.series.size(), limits::columns, "columns");
      })
      .and_then([&] {
        return answer.site ? within(answer.site->size(), limits::site_series,
                                    "site series")
                                 .and_then([&] {
                                   return detail::check_usgs_series(
                                       *answer.site, "site series");
                                 })
                           : Checked{};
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

std::uint64_t session_load(const core::StationTable& table) {
  detail::AxisPool pool;
  // A loop with a word: the axes are counted as the pool finds them.
  std::uint64_t axes = 0;
  for (const core::StationIndex i : table.stations()) {
    const auto times = table.times(i);
    axes += pool.add(times).is_new ? axis_load(times.size()) : 0;
  }
  return axes + (words::value_bytes * std::uint64_t{table.total_samples()});
}

std::uint64_t session_load(
    std::span<const core::HighWaterMark> marks) noexcept {
  return words::mark_bytes * std::uint64_t{marks.size()};
}

std::uint64_t session_load(const core::TimeSeries& series) noexcept {
  return axis_load(series.size()) +
         (words::value_bytes * std::uint64_t{series.size()});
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
      .and_then([&] { return check_view(session.view, places); })
      .and_then([&] {
        return within(session.answers.size(), limits::answers, "answers");
      })
      .and_then([&] { return each(session.answers, check_answer); })
      .and_then([&] {
        return require(words::data_load(session) <= limits::memory_bytes,
                       FormatErrc::over_limit, "memory");
      });
}

}  // namespace mov::io
