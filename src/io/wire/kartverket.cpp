// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/io/wire/kartverket.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <ratio>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/detail/civil_time.hpp"
#include "mov/io/detail/json_write.hpp"
#include "mov/io/detail/normalize.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/detail/text_position.hpp"
#include "mov/io/detail/xml_scan.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::wire::kartverket {

namespace {

namespace xml = io::detail::xml;
namespace gauge = core::gauge;
using core::VerticalDatum;

// ---- requests --------------------------------------------------------------

[[nodiscard]] Composed asked(std::vector<QueryParam> query) {
  return {.origin = Origin::kartverket,
          .path = "/tideapi.php",
          .query = std::move(query)};
}

[[nodiscard]] std::string minute_text(core::Time t) {
  const io::detail::CivilTime f = io::detail::civil_fields(t);
  return std::format("{:04}-{:02}-{:02}T{:02}:{:02}", f.year, f.month, f.day,
                     f.hour, f.minute);
}

[[nodiscard]] std::string_view word_of(Values values) noexcept {
  switch (values) {
    case Values::observed:
      return "obs";
    case Values::predicted:
      return "pre";
    case Values::both:
      break;
  }
  return "all";
}

// ---- answers ---------------------------------------------------------------

[[nodiscard]] const std::string* attribute(const xml::Start& tag,
                                           std::string_view name) {
  const auto found =
      std::ranges::find(tag.attributes, name, &xml::Attribute::name);
  return found == tag.attributes.end() ? nullptr : &found->value;
}

[[nodiscard]] bool says(const xml::Start& tag, std::string_view name,
                        std::string_view value) {
  const std::string* const text = attribute(tag, name);
  return text != nullptr and *text == value;
}

[[nodiscard]] std::optional<double> number(const xml::Start& tag,
                                           std::string_view name) {
  const std::string* const text = attribute(tag, name);
  if (text == nullptr) {
    return std::nullopt;
  }
  const auto value = io::detail::parse_double(*text);
  return value ? std::optional{*value} : std::nullopt;
}

// "2026-12-01T00:10:00+00:00": in UTC, as it was asked for.
[[nodiscard]] std::optional<core::Time> time_of(const xml::Start& tag) {
  constexpr std::string_view utc = "+00:00";
  const std::string* const text = attribute(tag, "time");
  if (text == nullptr or not text->ends_with(utc)) {
    return std::nullopt;
  }
  return io::detail::json_text::parse_timestamp(
      text->substr(0, text->size() - utc.size()) + "Z");
}

// The service has no codes for its errors, so its words tell.
[[nodiscard]] ServiceError refusal(std::string_view words) {
  std::string lower{words};
  std::ranges::transform(lower, lower.begin(), core::ascii::to_lower);
  const auto code = lower.contains("reference level")
                        ? ServiceErrc::datum_unavailable
                    : lower.contains("station") or lower.contains("position")
                        ? ServiceErrc::invalid_parameter
                        : ServiceErrc::unknown;
  return ServiceError::make(Origin::kartverket, code, words);
}

// What an `error` element refuses: the first words in it, or in an element of
// it. `scanner` has just read its tag.
[[nodiscard]] std::expected<ServiceError, Error> refusal_in(
    xml::Scanner& scanner) {
  // The elements that are open, the error's own among them.
  std::size_t open = 1;
  while (open > 0) {
    const auto event = scanner.next();
    if (not event) {
      return std::unexpected{event.error()};
    }
    if (const auto* const text = std::get_if<xml::Text>(&*event)) {
      return refusal(text->value);
    }
    open = std::holds_alternative<xml::Start>(*event) ? open + 1 : open - 1;
  }
  return refusal("");  // it says nothing
}

// Reads `body` and hands `take` each start tag but those of an error, whose
// text is the reply then. `take` gives the error that a tag is, if any.
template <std::invocable<const xml::Start&> Take>
[[nodiscard]] std::expected<std::optional<ServiceError>, Error> scan(
    std::string_view body, std::string_view content_type,
    const ReadContext& ctx, Take take) {
  if (content_type.starts_with("text/html")) {
    return ServiceError::make(Origin::kartverket,
                              ServiceErrc::unexpected_content, content_type);
  }
  auto scanner =
      xml::Scanner::open(body, ctx, xml::QualifiedAttributes::accepted);
  if (not scanner) {
    return std::unexpected{std::move(scanner).error()};
  }
  bool is_root = true;
  // A loop with a word: an error, in the text or of it, ends it.
  while (true) {
    const auto event = scanner->next();
    if (not event) {
      return std::unexpected{event.error()};
    }
    if (std::holds_alternative<xml::Finished>(*event)) {
      return std::nullopt;
    }
    const auto* const tag = std::get_if<xml::Start>(&*event);
    if (tag == nullptr) {
      continue;
    }
    if (tag->name == "error") {
      return refusal_in(*scanner);
    }
    if (is_root and tag->name != "tide") {
      return ServiceError::make(Origin::kartverket,
                                ServiceErrc::unexpected_content, tag->name);
    }
    if (std::optional<Error> wrong = take(*tag)) {
      return std::unexpected{*std::move(wrong)};
    }
    is_root = false;
  }
}

// The reply of a body that `scan` went through and `value` was made of.
template <class T, class Make>
[[nodiscard]] Reply<T> reply(
    std::expected<std::optional<ServiceError>, Error> scanned, Make make) {
  if (not scanned) {
    return std::unexpected{std::move(scanned).error()};
  }
  if (*scanned) {
    return std::variant<Read<T>, ServiceError>{**std::move(scanned)};
  }
  return make().transform([](Read<T> read) {
    return std::variant<Read<T>, ServiceError>{std::move(read)};
  });
}

// ---- the list --------------------------------------------------------------

enum class Skip : std::uint8_t { id, duplicate, position, name };
constexpr auto skip_subjects = std::to_array<io::detail::ReasonToken<Skip>>(
    {{.reason = Skip::id, .token = "id"},
     {.reason = Skip::duplicate, .token = "duplicate"},
     {.reason = Skip::position, .token = "position"},
     {.reason = Skip::name, .token = "name"}});
static_assert(io::detail::names_every_reason(skip_subjects, Skip::name));

using Gauge = core::GaugeStation<core::provider::Kartverket>;

[[nodiscard]] std::expected<Gauge, Skip> gauge_of(const xml::Start& tag) {
  const std::string* const code = attribute(tag, "code");
  auto id = Station::make(code != nullptr ? *code : "");
  if (not id) {
    return std::unexpected{Skip::id};
  }
  const auto lat = number(tag, "latitude");
  const auto lon = number(tag, "longitude");
  if (not lat or not lon) {
    return std::unexpected{Skip::position};
  }
  const auto location = core::Location::make({.lat = *lat, .lon = *lon});
  if (not location) {
    return std::unexpected{Skip::position};
  }
  const std::string* const name = attribute(tag, "name");
  auto text = core::StationText::make(
      std::string{core::ascii::trim(name != nullptr ? *name : "")});
  if (not text or text->empty()) {
    return std::unexpected{Skip::name};
  }
  return Gauge{.id = *std::move(id),
               .name = *std::move(text),
               .location = *location,
               .validity = {}};
}

class List {
 public:
  void take(const xml::Start& tag) {
    // The protocol's page says `station`, and the service sends `location`.
    if (tag.name != "location" and tag.name != "station") {
      return;
    }
    auto gauge = gauge_of(tag);
    if (gauge and not seen_.emplace(gauge->id.value()).second) {
      gauge = std::unexpected{Skip::duplicate};
    }
    if (not gauge) {
      ++skipped_.at(static_cast<std::size_t>(gauge.error()));
      return;
    }
    gauges_.push_back(*std::move(gauge));
  }

  [[nodiscard]] Read<std::vector<Gauge>> read() && {
    Read<std::vector<Gauge>> out{.value = std::move(gauges_), .warnings = {}};
    io::detail::append_counts(out.warnings, WarningCode::station_skipped,
                              skip_subjects, skipped_);
    return out;
  }

 private:
  std::vector<Gauge> gauges_;
  std::set<std::string, std::less<>> seen_;
  std::array<std::size_t, skip_subjects.size()> skipped_{};
};

// ---- levels ----------------------------------------------------------------

struct Level {
  std::string_view code;
  VerticalDatum datum;
};
constexpr std::array levels{
    Level{.code = "LAT", .datum = VerticalDatum::lat},
    Level{.code = "MSL", .datum = VerticalDatum::msl},
    Level{.code = "MLW", .datum = VerticalDatum::mlw},
    Level{.code = "MHW", .datum = VerticalDatum::mhw},
    Level{.code = "HAT", .datum = VerticalDatum::hat},
    Level{.code = "NN2000", .datum = VerticalDatum::nn2000},
    Level{.code = "CD", .datum = VerticalDatum::cd}};

[[nodiscard]] core::Length centimetres(double value) {
  constexpr double per_metre = 100.0;
  return core::Length::in(value / per_metre, core::LengthUnit::meter);
}

[[nodiscard]] Error inconsistent(std::string_view subject) {
  return io::detail::format_error(FormatErrc::inconsistent_metadata,
                                  std::string{subject});
}

/// Whether a `location` is `station`.
[[nodiscard]] bool is_of(const xml::Start& tag, const Station& station) {
  return says(tag, "code", station.value());
}

class Levels {
 public:
  explicit Levels(Station station) : station_{std::move(station)} {}

  [[nodiscard]] std::optional<Error> take(const xml::Start& tag) {
    if (tag.name == "location" or tag.name == "station") {
      is_ours_ = true;
      return is_of(tag, station_) ? std::nullopt
                                  : std::optional{inconsistent(tag.name)};
    }
    if (tag.name == "locationlevel") {
      if (not says(tag, "unit", "cm") or not says(tag, "reflevel", "CD")) {
        return inconsistent("locationlevel");
      }
      listed_ = true;
      return std::nullopt;
    }
    const std::string* const code = attribute(tag, "code");
    if (tag.name != "reflevel" or code == nullptr) {
      return std::nullopt;
    }
    const auto level = std::ranges::find(levels, *code, &Level::code);
    if (level == levels.end()) {
      return std::nullopt;
    }
    const auto value = number(tag, "value");
    if (not value) {
      return inconsistent(std::format("reflevel:{}", level->code));
    }
    heights_.push_back({.datum = level->datum, .height = centimetres(*value)});
    return std::nullopt;
  }

  [[nodiscard]] std::expected<Read<core::DatumTable>, Error> read() const {
    if (not listed_ or not is_ours_) {
      return std::unexpected{
          inconsistent(listed_ ? "location" : "locationlevel")};
    }
    const auto table =
        core::DatumTable::from_heights(VerticalDatum::cd, heights_);
    if (not table) {
      return std::unexpected{inconsistent("reflevel")};
    }
    return Read<core::DatumTable>{.value = *table, .warnings = {}};
  }

 private:
  Station station_;
  bool is_ours_ = false;
  bool listed_ = false;
  std::vector<core::DatumHeight> heights_;
};

// ---- values ----------------------------------------------------------------

/// One of the two series of an answer, as its rows come.
struct Rows {
  std::string_view type;
  std::string_view flag;
  core::Quantity quantity;
  core::TimeAxis times{};
  core::Column samples{};
};

[[nodiscard]] core::SeriesMeta meta_of(core::Quantity quantity) {
  // Both quantities are heights, which can have a datum.
  return core::SeriesMeta::make({.quantity = quantity,
                                 .label = "",
                                 .unit = core::Unit{core::LengthUnit::meter}})
      .assume_datum(VerticalDatum::cd)
      .value();
}

class Data {
 public:
  Data(std::string_view body, Station station)
      : body_{body}, station_{std::move(station)} {}

  [[nodiscard]] std::optional<Error> take(const xml::Start& tag) {
    if (tag.name == "location") {
      into_ = nullptr;
      is_ours_ = is_of(tag, station_);
      return is_ours_ ? std::nullopt : std::optional{inconsistent(tag.name)};
    }
    if (tag.name == "data") {
      return begin(tag);
    }
    if (tag.name == "waterlevel" and into_ != nullptr) {
      return row(tag);
    }
    return std::nullopt;
  }

  [[nodiscard]] std::expected<Read<gauge::Answer>, Error> read() && {
    Read<gauge::Answer> out;
    for (auto& [key, rows] : {std::pair{observed_key(), &observed_},
                              std::pair{predicted_key(), &predicted_}}) {
      if (std::ranges::all_of(rows->samples, &core::Sample::is_missing)) {
        continue;
      }
      const std::string subject = std::format("kartverket:{}", key.view());
      std::array<core::Column*, 1> columns{&rows->samples};
      const core::NormalizeReport report =
          io::detail::normalize_columns(rows->times, columns);
      auto series = core::TimeSeries::make(std::move(rows->times),
                                           std::move(rows->samples),
                                           meta_of(rows->quantity));
      if (not series) {
        return std::unexpected{inconsistent(subject)};
      }
      io::detail::add_normalize_warnings(out.warnings, report, subject);
      out.value.emplace(key, gauge::Answered{.series = *std::move(series),
                                             .zero = std::nullopt,
                                             .mean_over = std::nullopt});
    }
    return out;
  }

 private:
  // A block of values. A forecast, or what a later version adds, is not read.
  [[nodiscard]] std::optional<Error> begin(const xml::Start& tag) {
    into_ = says(tag, "type", observed_.type)    ? &observed_
            : says(tag, "type", predicted_.type) ? &predicted_
                                                 : nullptr;
    if (into_ != nullptr and not(is_ours_ and says(tag, "unit", "cm") and
                                 says(tag, "reflevelcode", "CD"))) {
      return inconsistent("data");
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<Error> row(const xml::Start& tag) {
    const auto time = time_of(tag);
    if (not time) {
      return Error{
          io::detail::error_at_offset(ParseErrc::bad_date, body_, tag.offset)};
    }
    const auto value = number(tag, "value");
    into_->times.push_back(*time);
    into_->samples.push_back(
        value and says(tag, "flag", into_->flag)
            ? core::finite_or_missing(
                  centimetres(*value).as(core::LengthUnit::meter))
            : core::Sample{core::Missing{}});
    return std::nullopt;
  }

  std::string_view body_;
  Station station_;
  bool is_ours_ = false;
  Rows observed_{.type = "observation",
                 .flag = "obs",
                 .quantity = core::Quantity::water_level};
  Rows predicted_{.type = "prediction",
                  .flag = "pre",
                  .quantity = core::Quantity::water_level_prediction};
  Rows* into_ = nullptr;
};

// A key of ours is always one.
[[nodiscard]] gauge::SeriesKey key_of(std::string_view text) {
  return gauge::SeriesKey::make(std::string{text}).value();
}

}  // namespace

gauge::SeriesKey observed_key() { return key_of("obs"); }
gauge::SeriesKey predicted_key() { return key_of("pre"); }

Composed station_list_target() {
  return asked({{.name = "tide_request", .value = "stationlist"},
                {.name = "type", .value = "perm"}});
}

Composed levels_target(const Station& station) {
  return asked({{.name = "tide_request", .value = "stationlevels"},
                {.name = "stationcode", .value = std::string{station.value()}},
                {.name = "refcode", .value = "cd"},
                {.name = "lang", .value = "en"}});
}

std::optional<std::vector<DataWindow>> DataWindow::over(core::TimeRange range) {
  // 64 bits: std::chrono::minutes may have 32, too few for year 9999.
  using Step = std::chrono::duration<std::int64_t, std::ratio<600>>;
  static_assert(Step{1} == cadence);
  constexpr core::WindowSpan longest =
      core::WindowSpan::of<365, std::chrono::days>();
  if (range.begin() < io::detail::imeds_first or
      range.end() > io::detail::imeds_end) {
    return std::nullopt;
  }
  // The range is not empty, and no less so on the grid.
  const auto on_the_grid =
      core::TimeRange::make(std::chrono::floor<Step>(range.begin()),
                            std::chrono::ceil<Step>(range.end()))
          .value();
  return core::to_vector(
      core::split(on_the_grid, longest) |
      std::views::transform(
          [](const core::TimeRange& window) { return DataWindow{window}; }));
}

Composed data_target(const Station& station, Values values,
                     const DataWindow& window) {
  const core::Time first = window.range().begin();
  // The end is open, and the service's is not.
  const core::Time last = window.range().end() - std::chrono::minutes{1};
  return asked({{.name = "tide_request", .value = "stationdata"},
                {.name = "stationcode", .value = std::string{station.value()}},
                {.name = "refcode", .value = "cd"},
                {.name = "fromtime", .value = minute_text(first)},
                {.name = "totime", .value = minute_text(last)},
                {.name = "datatype", .value = std::string{word_of(values)}},
                {.name = "interval", .value = "10"},
                {.name = "tzone", .value = "0"},
                {.name = "lang", .value = "en"}});
}

Reply<std::vector<Gauge>> read_station_list(std::string_view body,
                                            std::string_view content_type,
                                            const ReadContext& ctx) {
  List list;
  auto scanned = scan(body, content_type, ctx, [&list](const xml::Start& tag) {
    list.take(tag);
    return std::optional<Error>{};
  });
  return reply<std::vector<Gauge>>(
      std::move(scanned),
      [&list]() -> std::expected<Read<std::vector<Gauge>>, Error> {
        return std::move(list).read();
      });
}

Reply<core::DatumTable> read_levels(const Station& station,
                                    std::string_view body,
                                    std::string_view content_type,
                                    const ReadContext& ctx) {
  Levels found{station};
  auto scanned = scan(body, content_type, ctx, [&found](const xml::Start& tag) {
    return found.take(tag);
  });
  return reply<core::DatumTable>(std::move(scanned),
                                 [&found] { return found.read(); });
}

Reply<gauge::Answer> read_data(const Station& station, std::string_view body,
                               std::string_view content_type,
                               const ReadContext& ctx) {
  Data data{body, station};
  auto scanned = scan(body, content_type, ctx, [&data](const xml::Start& tag) {
    return data.take(tag);
  });
  return reply<gauge::Answer>(std::move(scanned),
                              [&data] { return std::move(data).read(); });
}

}  // namespace mov::io::wire::kartverket
