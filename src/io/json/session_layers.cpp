// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "../session_text.hpp"
#include "decode.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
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

namespace {

// What a warning calls settings that do not fit: the layer, the column and the
// fault.
[[nodiscard]] std::string subject_of(std::string_view layer,
                                     std::span<const core::SeriesMeta> schema,
                                     const core::SettingsError& error) {
  const std::string_view fault = core::to_token(error.fault);
  return error.column
      .transform([&](core::ColumnIndex k) {
        return std::format("{}: {}: {}", layer,
                           core::token(schema[k.value()].quantity()), fault);
      })
      .value_or(std::format("{}: {}", layer, fault));
}

// `shift`, of a series of `quantity` in `unit`, as this version calls it. Each
// shift adds one number, and whether a series in a unit of length is a height
// is for the registry to say: the writer's was another one.
[[nodiscard]] core::ColumnShift as_called_here(core::ColumnShift shift,
                                               const core::QuantityId& quantity,
                                               std::optional<core::Unit> unit) {
  const auto* const length =
      unit ? std::get_if<core::LengthUnit>(&*unit) : nullptr;
  const bool can_be_height = core::datum_applicable(quantity);
  if (const auto* const add = std::get_if<core::PlainOffset>(&shift)) {
    if (length != nullptr and can_be_height) {
      return core::Raise{.by = core::Length::in(add->by, *length)};
    }
    // The file does not say the unit, which is the column's.
    return core::PlainOffset{.by = add->by, .unit = std::move(unit)};
  }
  if (length == nullptr or can_be_height) {
    return shift;
  }
  const auto* const raise = std::get_if<core::Raise>(&shift);
  const core::Length by =
      raise != nullptr ? raise->by : std::get<core::Rebase>(shift).by;
  return core::PlainOffset{.by = by.as(*length), .unit = std::move(unit)};
}

}  // namespace

Decoded<SessionColor> Reader::color_of(const Value& v) {
  return opened(v, color_keep, "work.layers[].stations.color")
      .and_then([&]() -> Decoded<SessionColor> {
        const Value* const slot = json::member(v, "slot");
        const Value* const rgb = json::member(v, "rgb");
        if (slot == nullptr and rgb == nullptr) {
          return std::unexpected{no_alternative(v, color_keep)};
        }
        if (slot != nullptr and rgb != nullptr) {
          return std::unexpected{fault(ParseErrc::bad_member, v)};
        }
        constexpr std::size_t bytes = 256;
        const auto byte = [this](const Value& n) {
          return index_of(n, bytes).transform(
              [](std::size_t part) { return static_cast<std::uint8_t>(part); });
        };
        if (slot != nullptr) {
          return byte(*slot).transform([](std::uint8_t place) {
            return SessionColor{PaletteColor{.slot = place}};
          });
        }
        return list_of(*rgb, byte)
            .and_then([&](const std::vector<std::uint8_t>& parts)
                          -> Decoded<SessionColor> {
              if (parts.size() != 3) {
                return std::unexpected{fault(ParseErrc::bad_member, *rgb)};
              }
              return RgbColor{
                  .red = parts[0], .green = parts[1], .blue = parts[2]};
            });
      });
}

Decoded<core::ColumnStatement> Reader::stated_of(const Value& v) {
  constexpr std::string_view path{"work.layers[].stations.columns[].stated"};
  return opened(v, stated_keep, path)
      .and_then([&] {
        return io::collect(
            [&] {
              return if_there(v, "quantity", [&](const Value& s) {
                return token_of(s, std::string{path} + ".quantity",
                                core::parse_quantity_token);
              });
            },
            [&] {
              return if_there(v, "unit", [this](const Value& s) {
                return unit_text_of(s);
              });
            },
            [&] {
              return if_there(v, "datum", [&](const Value& s) {
                return datum_of(s, std::string{path} + ".datum");
              });
            });
      })
      .transform([](auto&& parts) {
        auto& [quantity, unit, datum] = parts;
        return core::ColumnStatement{
            .quantity = quantity, .unit = std::move(unit), .datum = datum};
      });
}

Decoded<core::ColumnShift> Reader::shift_of(const Value& v) {
  using Shift = core::ColumnShift;
  constexpr std::string_view path{"work.layers[].stations.columns[].shift"};
  const auto meters = [this](const Value& n) { return meters_of(n); };
  const auto datum = [&](std::string_view name) {
    return at(v, name, [&](const Value& s) {
      return datum_of(s, std::format("{}.{}", path, name));
    });
  };
  return opened(v, shift_keep, path).and_then([&]() -> Decoded<Shift> {
    // The first that is there; the others must not be.
    if (json::member(v, "raise_m") != nullptr) {
      return none_of(v, {"rebase_m", "from", "onto", "add"})
          .and_then([&] { return at(v, "raise_m", meters); })
          .transform(
              [](core::Length by) { return Shift{core::Raise{.by = by}}; });
    }
    if (json::member(v, "rebase_m") != nullptr) {
      return none_of(v, {"add"})
          .and_then([&] {
            return io::collect([&] { return at(v, "rebase_m", meters); },
                               [&] { return datum("from"); },
                               [&] { return datum("onto"); });
          })
          .transform([](const auto& parts) {
            const auto& [by, from, onto] = parts;
            return Shift{core::Rebase{.from = from, .by = by, .onto = onto}};
          });
    }
    if (json::member(v, "add") == nullptr) {
      return std::unexpected{no_alternative(v, shift_keep)};
    }
    return none_of(v, {"from", "onto"})
        .and_then([&] {
          return at(v, "add", [this](const Value& n) { return number_of(n); });
        })
        .transform(
            [](double by) { return Shift{core::PlainOffset{.by = by}}; });
  });
}

Decoded<Reader::ColumnDraft> Reader::column_of(const Value& v,
                                               std::vector<Warning>& warnings) {
  constexpr std::string_view path{"work.layers[].stations.columns[]"};
  return opened(v, column_keep, path)
      .and_then([&] {
        return io::collect(
            [&] { return meta_in(v, path, warnings); },
            [&] {
              return if_there(v, "stated",
                              [this](const Value& s) { return stated_of(s); });
            },
            [&] {
              return if_there(v, "scale",
                              [this](const Value& s) { return number_of(s); });
            },
            [&] {
              return if_there(v, "shift",
                              [this](const Value& s) { return shift_of(s); });
            });
      })
      .transform([&](auto&& parts) {
        auto& [meta, stated, scale, shift] = parts;
        core::ColumnSettings settings{
            .stated = std::move(stated).value_or(core::ColumnStatement{}),
            .scale = scale,
            .shift = std::move(shift)};
        const core::QuantityId quantity =
            core::quantity_with(meta, settings.stated);
        // As meta_in drops the column's own.
        if (settings.stated.datum and not core::datum_applicable(quantity)) {
          warnings.push_back({.code = WarningCode::session_datum_dropped,
                              .subject = std::string{core::token(quantity)}});
          settings.stated.datum.reset();
        }
        if (settings.shift) {
          settings.shift = as_called_here(
              *std::move(settings.shift), quantity,
              settings.stated.unit ? settings.stated.unit : meta.unit());
        }
        return ColumnDraft{.meta = std::move(meta),
                           .settings = std::move(settings)};
      });
}

Decoded<core::NativePoint> Reader::native_of(const Value& v) {
  const auto number = [this](const Value& n) { return number_of(n); };
  return opened(v, native_keep, "work.layers[].stations.station[].native")
      .and_then([&] {
        return io::collect([&] { return at(v, "x", number); },
                           [&] { return at(v, "y", number); },
                           [&] {
                             return at(v, "epsg", [this](const Value& n) {
                               return integer_of(
                                   n, 1, std::numeric_limits<int>::max());
                             });
                           });
      })
      .and_then([&](const auto& parts) -> Decoded<core::NativePoint> {
        const auto [x, y, epsg] = parts;
        const auto crs = core::Epsg::make(static_cast<int>(epsg));
        if (not crs) {
          return std::unexpected{fault(ParseErrc::out_of_range, v)};
        }
        return core::NativePoint::make({.x = x, .y = y}, *crs)
            .transform_error([&](const auto& /*not finite*/) {
              return fault(ParseErrc::out_of_range, v);
            });
      });
}

// The network of a layer's station. One that is not known is no reason to
// leave the station out: it has no source then, as in station netCDF.
Decoded<std::optional<core::DataSource>> Reader::source_of(const Value& v) {
  return left_out_if_newer(token_of(
      v, "work.layers[].stations.station[].network", core::parse_data_source));
}

Decoded<core::FileStation> Reader::file_station_of(const Value& v) {
  return opened(v, station_keep, "work.layers[].stations.station[]")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(
                  v, "id", [this](const Value& s) -> Decoded<core::StationKey> {
                    return word_of(s).and_then(
                        [&](std::string_view text)
                            -> Decoded<core::StationKey> {
                          auto key = core::StationKey::make(std::string{text});
                          if (not key) {
                            return std::unexpected{
                                fault(ParseErrc::bad_member, s)};
                          }
                          return *std::move(key);
                        });
                  });
            },
            [&] {
              return at(v, "name",
                        [this](const Value& s) { return name_of(s); });
            },
            [&] { return position_in(v); },
            [&] {
              return if_there(v, "native",
                              [this](const Value& s) { return native_of(s); });
            },
            [&] {
              return if_there(v, "network",
                              [this](const Value& s) { return source_of(s); });
            });
      })
      .transform([](auto&& parts) {
        auto& [id, name, location, native, source] = parts;
        return core::FileStation{.id = std::move(id),
                                 .name = std::move(name),
                                 .location = location,
                                 .native = native,
                                 .source = source.value_or(std::nullopt)};
      });
}

Decoded<std::optional<StationsDraft>> Reader::stations_of(
    const Value& v, std::string_view name, std::vector<Warning>& warnings) {
  // For information only: a layer of a kind that is not known is shown too.
  const auto kind = [this](const Value& s) {
    return left_out_if_newer(
        token_of(s, "work.layers[].stations.kind", [](std::string_view word) {
          const auto known = std::ranges::find(
              station_kinds, word, [](FileType k) { return to_token(k); });
          return known != station_kinds.end() ? std::optional{*known}
                                              : std::nullopt;
        }));
  };
  // How it looks is no reason to leave the layer out either.
  const auto line = [this](const Value& s) {
    return left_out_if_newer(
        token_of(s, "work.layers[].stations.line", line_tokens));
  };
  return opened(v, stations_keep, "work.layers[].stations")
      .and_then([&] {
        return io::collect(
            [&] { return if_there(v, "kind", kind); },
            [&] {
              return at(v, "role", [this](const Value& s) {
                return token_of(s, "work.layers[].stations.role", role_tokens);
              });
            },
            [&] {
              return at(v, "color",
                        [this](const Value& s) { return color_of(s); });
            },
            [&] { return if_there(v, "line", line); },
            [&] {
              return at(v, "time_shift_ms",
                        [this](const Value& s) { return ms_of(s); });
            },
            [&] {
              return at(v, "columns", [&](const Value& list) {
                return list_of(list, [&](const Value& c) {
                  return column_of(c, warnings);
                });
              });
            },
            [&] {
              return at(v, "station", [this](const Value& list) {
                return list_of(list, [this](const Value& s) {
                  return file_station_of(s);
                });
              });
            });
      })
      .transform([&](auto&& parts) -> std::optional<StationsDraft> {
        auto& [of, role, color, drawn, later, columns, stations] = parts;
        auto schema = core::to_vector(
            columns | std::views::transform(&ColumnDraft::meta));
        auto settings = core::SeriesSettings::make(
            schema,
            {.later = later,
             .columns = core::to_vector(
                 columns | std::views::transform(&ColumnDraft::settings))});
        if (not settings) {
          warnings.push_back(
              {.code = WarningCode::session_settings_unfit,
               .subject = subject_of(name, schema, settings.error())});
          return std::nullopt;
        }
        return StationsDraft{
            .kind = of.value_or(std::nullopt),
            .role = role,
            .color = color,
            .line = drawn.value_or(std::nullopt).value_or(LineStyle::solid),
            .columns = std::move(schema),
            .settings = *std::move(settings),
            .stations = std::move(stations)};
      });
}

Decoded<MarksDraft> Reader::marks_of(const Value& v) {
  const auto classes = [this](const Value& list) {
    return list_of(list, [this](const Value& n) { return meters_of(n); })
        .and_then([&](const std::vector<core::Length>& given)
                      -> Decoded<core::ErrorClasses> {
          core::ErrorClasses::Breaks values{};
          if (given.size() != values.size()) {
            return std::unexpected{fault(ParseErrc::bad_member, list)};
          }
          std::ranges::copy(given, values.begin());
          const auto made = core::ErrorClasses::make(values);
          if (not made) {
            return std::unexpected{fault(ParseErrc::out_of_range, list)};
          }
          return *made;
        });
  };
  const auto band =
      [this](const Value& n) -> Decoded<std::optional<core::MarkBand>> {
    if (json::is_null(n)) {
      return std::optional<core::MarkBand>{};
    }
    return integer_of(n, 1, 3).transform([](std::int64_t width) {
      return std::optional{static_cast<core::MarkBand>(width)};
    });
  };
  return opened(v, marks_keep, "work.layers[].marks")
      .and_then([&] {
        return io::collect(
            [&] {
              return at(v, "unit", [this](const Value& s) {
                return token_of(s, "work.layers[].marks.unit",
                                mark_unit_tokens);
              });
            },
            [&] { return at(v, "breaks_m", classes); },
            [&] {
              return at(v, "plot", [&](const Value& plot) {
                return opened(plot, plot_keep, "work.layers[].marks.plot")
                    .and_then([&] {
                      return io::collect(
                          [&] {
                            return at(plot, "intercept", [&](const Value& s) {
                              return token_of(
                                  s, "work.layers[].marks.plot.intercept",
                                  intercept_tokens);
                            });
                          },
                          [&] { return at(plot, "band", band); });
                    });
              });
            });
      })
      .transform([](const auto& parts) {
        const auto& [unit, breaks_m, plot] = parts;
        const auto& [intercept, width] = plot;
        return MarksDraft{.unit = unit,
                          .classes = breaks_m,
                          .intercept = intercept,
                          .band = width};
      });
}

Decoded<std::optional<LayerDraft>> Reader::layer_of(
    const Value& v, std::vector<Warning>& warnings) {
  using Data = std::variant<StationsDraft, MarksDraft>;
  const Value* const stations = json::member(v, "stations");
  const auto text = [this](const Value& s) { return name_of(s); };
  return io::collect(
             [&] { return at(v, "name", text); },
             [&] {
               return at(v, "source", text)
                   .and_then([&](core::StationText source)
                                 -> Decoded<core::StationText> {
                     if (not is_file_name(source.view())) {
                       return std::unexpected{fault(
                           ParseErrc::bad_member, *json::member(v, "source"))};
                     }
                     return source;
                   });
             },
             [&] {
               return at(v, "shown",
                         [this](const Value& b) { return bool_of(b); });
             },
             [&]() -> Decoded<std::optional<Data>> {
               if (stations != nullptr) {
                 return stations_of(*stations, subject_in(v, "name"), warnings)
                     .transform([](std::optional<StationsDraft> s) {
                       return std::move(s).transform([](StationsDraft draft) {
                         return Data{std::move(draft)};
                       });
                     });
               }
               return at(v, "marks", [this](const Value& m) {
                 return marks_of(m).transform([](const MarksDraft& marks) {
                   return std::optional{Data{marks}};
                 });
               });
             })
      .transform([](auto&& parts) -> std::optional<LayerDraft> {
        auto& [name, source, shown, data] = parts;
        if (not data) {
          return std::nullopt;
        }
        return LayerDraft{.name = std::move(name),
                          .source = std::move(source),
                          .shown = shown,
                          .data = *std::move(data)};
      });
}

// How many data lines a layer has: known also of a layer that is left out.
Decoded<LayerLines> Reader::lines_of(const Value& layer) const {
  const Value* const stations = json::member(layer, "stations");
  const Value* const marks = json::member(layer, "marks");
  if (stations != nullptr and marks != nullptr) {
    return std::unexpected{fault(ParseErrc::bad_member, *marks)};
  }
  if (marks != nullptr) {
    return MarkLine{};
  }
  if (stations == nullptr) {
    if (not newer_) {
      return std::unexpected{fault(ParseErrc::bad_member, layer)};
    }
    return UnknownLines{};
  }
  const auto size = [this](const Value& list) {
    return array_of(list).transform(
        [](const json::Array* elements) { return elements->size(); });
  };
  return io::collect([&] { return at(*stations, "station", size); },
                     [&] { return at(*stations, "columns", size); })
      .and_then([&](const auto& sizes) -> Decoded<LayerLines> {
        const auto [rows, columns] = sizes;
        if (columns == 0) {
          return std::unexpected{fault(ParseErrc::bad_member,
                                       *json::member(*stations, "columns"))};
        }
        return SeriesLines{.stations = rows, .columns = columns};
      });
}

}  // namespace mov::io::detail::session
