// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/detail/reporting.hpp"
#include "mov/io/detail/session_header.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "session_decode.hpp"
#include "session_keep.hpp"
#include "session_reader.hpp"

namespace mov::io::detail::session {

Decoded<AnswerDraft> Reader::answer_draft_of(const Value& v) {
  const auto station = [&](const Value& s) {
    return opened(s, pick_keep, "answer.station").and_then([&] {
      return choice_in(s, "answer.station");
    });
  };
  const auto site = [&](const Value& list) {
    return list_of(list,
                   [this](const Value& row) {
                     return usgs_series_of(row, "answer.site[]");
                   })
        .and_then([&](std::vector<core::usgs::SeriesInfo> rows)
                      -> Decoded<core::usgs::SeriesSet> {
          auto set = core::usgs::SeriesSet::make(std::move(rows));
          if (not set) {
            return std::unexpected{fault(ParseErrc::bad_member, list)};
          }
          return *std::move(set);
        });
  };
  const auto column = [this](const Value& c) {
    constexpr std::string_view path{"answer.columns[]"};
    return opened(c, answer_column_keep, path).and_then([&] {
      return io::collect(
          [&] {
            return at(c, "role", [&](const Value& s) {
              return token_of(s, std::string{path} + ".role",
                              answer_role_tokens);
            });
          },
          [&] { return meta_in(c, path); });
    });
  };
  return io::collect(
             [&] {
               return at(v, "range", [this](const Value& r) {
                 return range_of(r, "answer.range");
               });
             },
             [&] { return at(v, "station", station); },
             [&] {
               return at(v, "at", [this](const Value& r) {
                 return bounds_of(r, "answer.at");
               });
             },
             [&] {
               return at(v, "fetched",
                         [this](const Value& t) { return time_of(t); });
             },
             [&] {
               return at(v, "name",
                         [this](const Value& s) { return name_of(s); });
             },
             [&] { return position_in(v); },
             [&] { return if_there(v, "site", site); },
             [&] {
               return at(v, "columns", [&](const Value& list) {
                 return list_of(list, column);
               });
             })
      .transform([](auto&& parts) {
        auto& [range, choice, at_time, fetched, name, location, series,
               columns] = parts;
        return AnswerDraft{
            .answer = SessionAnswer{.range = range,
                                    .station = std::move(choice),
                                    .at = at_time,
                                    .fetched = fetched,
                                    .name = std::move(name),
                                    .location = location,
                                    .site = std::move(series)},
            .roles = core::to_vector(columns | std::views::elements<0>),
            .schema = core::to_vector(columns | std::views::elements<1>)};
      });
}

Decoded<AnswerPart> Reader::answer_of(const Value& answer,
                                      std::vector<Warning>& warnings) {
  const auto size = [this](const Value& list) {
    return array_of(list).transform(
        [](const json::Array* elements) { return elements->size(); });
  };
  return opened(answer, answer_keep, "answer")
      .and_then([&] {
        return io::collect(
            [&] { return at(answer, "columns", size); },
            [&] { return left_out_if_newer(answer_draft_of(answer)); });
      })
      .transform([&](auto&& parts) {
        auto& [series, draft] = parts;
        if (not draft) {
          const Value* const name = json::member(answer, "name");
          const std::string* const text =
              name != nullptr ? json::as_string(*name) : nullptr;
          warnings.push_back(
              {.code = WarningCode::session_answer_dropped,
               .subject = text != nullptr ? subject_of(*text) : std::string{}});
        }
        return AnswerPart{.series = series, .answer = std::move(draft)};
      });
}

Decoded<core::TimeAxis> Reader::axis_of(const Value& runs,
                                        MemoryBudget& budget) const {
  // Checked and counted before a time is made: a few bytes can ask for
  // millions.
  std::size_t count = 0;
  std::optional<core::Time> last;
  const auto run_of = [&](const Value& v) -> Decoded<AxisRun> {
    const auto numbers = array_of(v);
    if (not numbers) {
      return std::unexpected{numbers.error()};
    }
    if ((*numbers)->size() != numbers_of_run) {
      return std::unexpected{fault(ParseErrc::bad_member, v)};
    }
    const json::Array& n = **numbers;
    const auto read = io::collect(
        [&] { return time_of(n[0]); },
        [&] { return integer_of(n[1], 1, 2 * core::max_abs_time_ms); },
        [&] { return integer_of(n[2], 1, std::int64_t{limits::values}); });
    if (not read) {
      return std::unexpected{read.error()};
    }
    const auto [start, step, times] = *read;
    // Divided, not multiplied: the product could overflow.
    const std::int64_t room =
        core::max_abs_time_ms - start.time_since_epoch().count();
    const bool ends_in_range = times == 1 or step <= room / (times - 1);
    const bool is_later = not last or start > *last;
    if (not ends_in_range or not is_later) {
      return std::unexpected{fault(ParseErrc::out_of_range, v)};
    }
    const AxisRun run{.start = start,
                      .step = std::chrono::milliseconds{step},
                      .count = static_cast<std::size_t>(times)};
    last = start + (run.step * (times - 1));
    count += run.count;
    if (count > limits::values) {
      return std::unexpected{fault(ParseErrc::too_large, v)};
    }
    return run;
  };
  return list_of(runs, run_of)
      .and_then(
          [&](const std::vector<AxisRun>& read) -> Decoded<core::TimeAxis> {
            if (not budget.take(1, axis_bytes) or
                not budget.take(count, time_bytes)) {
              return std::unexpected{fault(ParseErrc::too_large, runs)};
            }
            core::TimeAxis times;
            times.reserve(count);
            for (const AxisRun& run : read) {
              std::ranges::transform(
                  std::views::iota(std::int64_t{0},
                                   static_cast<std::int64_t>(run.count)),
                  std::back_inserter(times), [&run](std::int64_t i) {
                    return run.start + (run.step * i);
                  });
            }
            return times;
          });
}

namespace {

// A sample of `value` with its word in `status`; nullopt when they disagree.
std::optional<core::Sample> with_status(core::Sample sample,
                                        const Value& word) {
  const std::string* const text = json::as_string(word);
  if (text == nullptr) {
    return std::nullopt;
  }
  if (*text == "dry" and sample.is_missing()) {
    return core::Sample{core::Dry{}};
  }
  if (*text == (sample.is_value() ? "value" : "missing")) {
    return sample;
  }
  return std::nullopt;
}

}  // namespace

Decoded<std::vector<core::Sample>> Reader::samples_in(
    const Value& series) const {
  const auto values =
      at(series, "value", [this](const Value& list) { return array_of(list); });
  if (not values) {
    return std::unexpected{values.error()};
  }
  auto samples =
      core::traverse(**values, [this](const Value& v) -> Decoded<core::Sample> {
        if (json::is_null(v)) {
          return core::Sample{};
        }
        return number_of(v).transform(core::finite_or_missing);
      });
  const Value* const status = json::member(series, "status");
  if (not samples or status == nullptr) {
    return samples;
  }
  const auto words = array_of(*status);
  if (not words) {
    return std::unexpected{words.error()};
  }
  if ((*words)->size() != samples->size()) {
    return std::unexpected{fault(ParseErrc::count_mismatch, *status)};
  }
  for (auto&& [word, sample] : std::views::zip(**words, *samples)) {
    const std::optional<core::Sample> read = with_status(sample, word);
    if (not read) {
      return std::unexpected{fault(ParseErrc::bad_member, word)};
    }
    sample = *read;
  }
  return samples;
}

Decoded<DataLine> Reader::series_line_of(const Value& series,
                                         MemoryBudget& budget) {
  constexpr std::size_t any = std::numeric_limits<std::uint32_t>::max();
  const auto place = [this](const Value& n) { return index_of(n, any); };
  const auto owner = [&]() -> Decoded<DataOwner> {
    if (json::member(series, "answer") != nullptr) {
      return none_of(series, {"layer", "station"})
          .and_then([&] {
            return io::collect([&] { return at(series, "answer", place); },
                               [&] { return at(series, "column", place); });
          })
          .transform([](const auto& at_places) {
            const auto [a, k] = at_places;
            return DataOwner{ColumnOfAnswer{.answer = a, .column = k}};
          });
    }
    return io::collect([&] { return at(series, "layer", place); },
                       [&] { return at(series, "station", place); },
                       [&] { return at(series, "column", place); })
        .transform([](const auto& at_places) {
          const auto [l, i, k] = at_places;
          return DataOwner{
              ColumnOfLayer{.layer = l, .station = i, .column = k}};
        });
  };
  return opened(series, series_keep, "series")
      .and_then([&] {
        return io::collect(
            owner, [&] { return at(series, "axis", place); },
            [&]() -> Decoded<std::size_t> {
              // Counted before they are made.
              return at(series, "value", [&](const Value& list) {
                return array_of(list).and_then(
                    [&](const json::Array* values) -> Decoded<std::size_t> {
                      if (not budget.take(values->size(), value_bytes)) {
                        return std::unexpected{
                            fault(ParseErrc::too_large, list)};
                      }
                      return values->size();
                    });
              });
            },
            [&] { return samples_in(series); });
      })
      .transform([](auto&& parts) {
        auto& [whose, axis, count, samples] = parts;
        return DataLine{
            .owner = whose,
            .data = SeriesLine{.axis = axis, .samples = std::move(samples)}};
      });
}

Decoded<core::HighWaterMark> Reader::mark_of(const Value& v) const {
  return array_of(v).and_then(
      [&](const json::Array* numbers) -> Decoded<core::HighWaterMark> {
        if (numbers->size() != numbers_of_mark) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        const json::Array& n = *numbers;
        return io::collect(
                   [&] { return location_of(n[1], n[0]); },
                   [&] { return elevation_of(n[2]); },
                   [&] { return elevation_of(n[3]); },
                   [&]() -> Decoded<core::WetDry> {
                     if (json::is_null(n[4])) {
                       return core::Dry{};
                     }
                     return elevation_of(n[4]).transform(
                         [](core::Length height) {
                           return core::WetDry{core::Wet{.elevation = height}};
                         });
                   })
            .transform([](const auto& parts) {
              const auto& [location, ground, observed, modeled] = parts;
              return core::HighWaterMark{.location = location,
                                         .ground = ground,
                                         .observed = observed,
                                         .modeled = modeled};
            });
      });
}

Decoded<DataLine> Reader::mark_line_of(const Value& marks,
                                       MemoryBudget& budget) {
  return opened(marks, mark_line_keep, "marks")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(marks, "layer", [this](const Value& n) {
                return index_of(n, std::numeric_limits<std::uint32_t>::max());
              });
            },
            [&] {
              return at(marks, "mark", [&](const Value& list) {
                return array_of(list)
                    .and_then([&](const json::Array* rows) -> Decoded<void> {
                      if (not budget.take(rows->size(), mark_bytes)) {
                        return std::unexpected{
                            fault(ParseErrc::too_large, list)};
                      }
                      return {};
                    })
                    .and_then([&] {
                      return list_of(list, [this](const Value& row) {
                        return mark_of(row);
                      });
                    });
              });
            });
      })
      .transform([](auto&& parts) {
        auto& [layer, rows] = parts;
        return DataLine{.owner = MarksOfLayer{.layer = layer},
                        .data = std::move(rows)};
      });
}

}  // namespace mov::io::detail::session
