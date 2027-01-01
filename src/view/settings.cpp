// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/settings.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/display.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/state_key.hpp"
#include "mov/view/type_states.hpp"

namespace mov::view {

namespace {

// The keys (docs/gui-design.md §4.10).
constexpr Choice theme_tokens{
    std::array{std::pair{ThemePreference::system, std::string_view{"System"}},
               std::pair{ThemePreference::light, std::string_view{"Light"}},
               std::pair{ThemePreference::dark, std::string_view{"Dark"}}}};
constexpr SettingKey<ThemePreference, decltype(theme_tokens)> theme_key{
    .name = "appearance/theme", .codec = theme_tokens};
constexpr SettingKey<bool, Flag> reduce_motion_key{
    .name = "appearance/reduceMotion", .codec = {}};
constexpr SettingKey<bool, Flag> updates_enabled_key{.name = "updates/enabled",
                                                     .codec = {}};
constexpr Choice unit_tokens{std::array{
    std::pair{core::UnitSystem::metric, std::string_view{"metric"}},
    std::pair{core::UnitSystem::english, std::string_view{"english"}}}};
constexpr SettingKey<core::UnitSystem, decltype(unit_tokens)> units_key{
    .name = "defaults/units", .codec = unit_tokens};

/// The display zone: `System`, or a zone id (ZoneId's spelling). Whether
/// the platform knows a well-formed id is the app's question.
struct ZoneCodec {
  [[nodiscard]] static std::expected<DisplayZone, ValueFault> parse(
      std::string_view text) {
    if (text == system_zone_token) {
      return SystemZone{};
    }
    return ZoneId::make(text)
        .transform([](ZoneId id) -> DisplayZone { return id; })
        .transform_error([](ZoneIdError) { return ValueFault::unreadable; });
  }
  [[nodiscard]] static std::string format(const DisplayZone& zone) {
    return std::visit(
        core::Overloaded{
            [](SystemZone) { return std::string{system_zone_token}; },
            [](const ZoneId& id) { return std::string{id.view()}; }},
        zone);
  }
};
constexpr SettingKey<DisplayZone, ZoneCodec> display_zone_key{
    .name = "defaults/displayZone", .codec = {}};
constexpr SettingKey<bool, Flag> first_run_dismissed_key{
    .name = "state/firstRunDismissed", .codec = {}};
constexpr SettingKey<bool, Flag> side_panel_open_key{
    .name = "state/sidePanelOpen", .codec = {}};

/// `map/basemap`: "followTheme", or a basemap's setting_value
/// (basemap_table).
struct BasemapCodec {
  static constexpr std::string_view follow_theme = "followTheme";

  [[nodiscard]] static constexpr std::expected<std::optional<Basemap>,
                                               ValueFault>
  parse(std::string_view text) noexcept {
    if (text == follow_theme) {
      return std::optional<Basemap>{};
    }
    const auto row =
        std::ranges::find(basemap_table, text, &BasemapInfo::setting_value);
    if (row == basemap_table.end()) {
      return std::unexpected{ValueFault::unreadable};
    }
    return std::optional{row->basemap};
  }
  [[nodiscard]] static std::string format(std::optional<Basemap> chosen) {
    return std::string{chosen ? info(*chosen).setting_value : follow_theme};
  }
};
static_assert(SettingCodec<BasemapCodec, std::optional<Basemap>>);
constexpr SettingKey<std::optional<Basemap>, BasemapCodec> basemap_key{
    .name = "map/basemap", .codec = {}};
constexpr SettingKey<bool, Flag> satellite_labels_key{
    .name = "map/satelliteLabels", .codec = {}};
static_assert(SettingCodec<TileCacheSize, TileCacheMiB>);
constexpr SettingKey<TileCacheMiB, TileCacheSize> tile_cache_key{
    .name = "map/tileCacheMiB", .codec = {}};

/// `defaults/hwmBreaks…`: the seven breaks in `unit`,
/// "-1.5,-1,-0.5,0,0.5,1,1.5", to a tenth of a nanometre, which is finer than
/// they are compared (core::ErrorClasses).
struct BreaksCodec {
  core::MarkUnit unit;

  [[nodiscard]] std::expected<core::ErrorClasses, ValueFault> parse(
      std::string_view text) const {
    const auto numbers = core::to_vector(
        std::views::split(text, ',') |
        std::views::transform([](const auto& part) {
          return io::detail::parse_double(std::string_view{part});
        }));
    core::ErrorClasses::Breaks breaks{};
    if (numbers.size() != breaks.size() or
        not std::ranges::all_of(numbers,
                                [](const auto& n) { return n.has_value(); })) {
      return std::unexpected{ValueFault::unreadable};
    }
    std::ranges::transform(numbers, breaks.begin(), [this](const auto& n) {
      return core::Length::in(*n, core::length_unit(unit));
    });
    // They do not rise, or are too large to be told apart.
    return core::ErrorClasses::make(breaks).transform_error(
        [](core::ClassBreaksError) { return ValueFault::out_of_range; });
  }
  [[nodiscard]] std::string format(const core::ErrorClasses& classes) const {
    return core::joined(
        classes.breaks(), ",", [this](std::string& out, core::Length b) {
          constexpr double steps = 1e10;
          const double v = b.as(core::length_unit(unit));
          // Adding 0 makes a negative zero positive.
          out += std::format("{}", (std::round(v * steps) / steps) + 0.0);
        });
  }
};
static_assert(SettingCodec<BreaksCodec, core::ErrorClasses>);
static_assert(SettingCodec<PairingToleranceSize, PairingTolerance>);
constexpr SettingKey<PairingTolerance, PairingToleranceSize>
    pairing_tolerance_key{.name = "defaults/pairingToleranceMeters",
                          .codec = {}};

using BreaksKey = SettingKey<std::optional<core::ErrorClasses>,
                             OrEmpty<core::ErrorClasses, BreaksCodec>>;
constexpr BreaksKey breaks_meters_key{
    .name = "defaults/hwmBreaksMeters",
    .codec = {.codec = {.unit = core::MarkUnit::meter}}};
constexpr BreaksKey breaks_feet_key{
    .name = "defaults/hwmBreaksFeet",
    .codec = {.codec = {.unit = core::MarkUnit::foot}}};

constexpr SettingKey<GroupStates, StateList> network_groups_key{
    .name = "state/networkGroups", .codec = {.is_key = &is_group_key}};
constexpr SettingKey<TypeStates, StateList> network_types_key{
    .name = "state/networkTypes", .codec = {.is_key = &is_type_key}};
constexpr SettingKey<std::vector<SavedStation>, SavedStationList> favorites_key{
    .name = "state/favorites", .codec = {.cap = favorites_cap}};
constexpr SettingKey<std::vector<SavedStation>, SavedStationList> recents_key{
    .name = "state/recents", .codec = {.cap = recents_cap}};
constexpr SettingKey<std::vector<std::filesystem::path>, RecentFileList>
    recent_sessions_key{.name = "state/recentSessions",
                        .codec = {.cap = recent_sessions_cap}};

/// RecentFileList writes it as it is.
[[nodiscard]] constexpr bool stands_for_itself(char8_t byte) noexcept {
  return byte > u8' ' and byte <= u8'~' and byte != u8'%' and byte != u8',';
}

/// The path that RecentFileList wrote as `text`; nullopt for an escape that is
/// none, for one of a zero, which no path holds, and on Windows, whose paths
/// are text, for bytes that are no UTF-8: the path's constructor would throw.
[[nodiscard]] std::optional<std::filesystem::path> unescaped(
    std::string_view text) {
  std::u8string bytes;
  bytes.reserve(text.size());
  while (not text.empty()) {
    if (text.front() != '%') {
      bytes += static_cast<char8_t>(text.front());
      text.remove_prefix(1);
      continue;
    }
    constexpr std::size_t length = 3;  // "%2C"
    const std::string_view digits = text.substr(0, length).substr(1);
    unsigned byte = 0;
    const auto [end, failed] =
        std::from_chars(digits.data(), digits.data() + digits.size(), byte, 16);
    if (digits.size() != length - 1 or failed != std::errc{} or
        end != digits.data() + digits.size() or byte == 0) {
      return std::nullopt;
    }
    bytes += static_cast<char8_t>(byte);
    text.remove_prefix(length);
  }
  if constexpr (std::same_as<std::filesystem::path::value_type, wchar_t>) {
    if (not core::is_valid_utf8(std::string{bytes.begin(), bytes.end()})) {
      return std::nullopt;
    }
  }
  return std::filesystem::path{bytes};
}

/// `state/camera`: "lat,lon,zoom level", each the shortest decimal that
/// reads back as the value (CameraPosition's are rounded, so short).
struct CameraCodec {
  [[nodiscard]] static std::expected<CameraPosition, ValueFault> parse(
      std::string_view text) {
    std::array<double, 3> numbers{};
    for (std::size_t i = 0; i < numbers.size(); ++i) {
      const std::size_t comma = text.find(',');
      const bool last = i + 1 == numbers.size();
      if (last != (comma == std::string_view::npos)) {
        return std::unexpected{ValueFault::unreadable};
      }
      const auto number = io::detail::parse_double(text.substr(0, comma));
      if (not number) {
        return std::unexpected{ValueFault::unreadable};
      }
      numbers[i] = *number;
      text.remove_prefix(last ? text.size() : comma + 1);
    }
    // parse_double gives only finite numbers: any error is a range's.
    return CameraPosition::make({.lat = numbers[0], .lon = numbers[1]},
                                numbers[2])
        .transform_error(
            [](CameraPositionError) { return ValueFault::out_of_range; });
  }
  [[nodiscard]] static std::string format(const CameraPosition& camera) {
    return std::format("{},{},{}", camera.center().lat(), camera.center().lon(),
                       camera.zoom_level());
  }
};
static_assert(SettingCodec<CameraCodec, CameraPosition>);
constexpr SettingKey<CameraPosition, CameraCodec> camera_key{
    .name = "state/camera", .codec = {}};

// The update check's record (state/updates/*): each key empty for none.

/// A time in UTC as RFC 3339 with milliseconds, "2026-12-19T09:12:00.000Z".
struct Rfc3339 {
  [[nodiscard]] static std::expected<core::Time, ValueFault> parse(
      std::string_view text) noexcept {
    return core::parse_rfc3339(text).transform_error(
        [](const core::DateTimeError&) { return ValueFault::unreadable; });
  }
  [[nodiscard]] static std::string format(core::Time time) {
    return std::format("{:%FT%T}Z", time);
  }
};
/// An HTTP entity tag as the server sent it (fetch::EntityTag::make).
struct EntityTagText {
  [[nodiscard]] static std::expected<fetch::EntityTag, ValueFault> parse(
      std::string_view text) {
    auto tag = fetch::EntityTag::make(text);
    if (not tag) {
      return std::unexpected{ValueFault::unreadable};
    }
    return *std::move(tag);
  }
  [[nodiscard]] static std::string format(const fetch::EntityTag& tag) {
    return std::string{tag.view()};
  }
};
/// "5.1.0" (core::parse_version).
struct VersionText {
  [[nodiscard]] static constexpr std::expected<core::VersionNumber, ValueFault>
  parse(std::string_view text) noexcept {
    const auto version = core::parse_version(text);
    if (not version) {
      return std::unexpected{ValueFault::unreadable};
    }
    return *version;
  }
  [[nodiscard]] static std::string format(core::VersionNumber version) {
    return core::to_string(version);
  }
};
/// A release page of the project: what the app may open.
struct ReleasePage {
  [[nodiscard]] static std::expected<std::string, ValueFault> parse(
      std::string_view text) {
    if (not text.starts_with(io::wire::github::release_page_prefix)) {
      return std::unexpected{ValueFault::unreadable};
    }
    return std::string{text};
  }
  [[nodiscard]] static std::string format(const std::string& url) {
    return url;
  }
};
static_assert(SettingCodec<Rfc3339, core::Time>);
static_assert(SettingCodec<EntityTagText, fetch::EntityTag>);
static_assert(SettingCodec<VersionText, core::VersionNumber>);
static_assert(SettingCodec<ReleasePage, std::string>);

constexpr SettingKey<std::optional<core::Time>, OrEmpty<core::Time, Rfc3339>>
    update_checked_key{.name = "state/updates/checked", .codec = {}};
constexpr SettingKey<std::optional<fetch::EntityTag>,
                     OrEmpty<fetch::EntityTag, EntityTagText>>
    update_etag_key{.name = "state/updates/etag", .codec = {}};
constexpr SettingKey<std::optional<core::VersionNumber>,
                     OrEmpty<core::VersionNumber, VersionText>>
    update_latest_key{.name = "state/updates/latest", .codec = {}};
constexpr SettingKey<std::optional<std::string>,
                     OrEmpty<std::string, ReleasePage>>
    update_url_key{.name = "state/updates/url", .codec = {}};

/// The two keys as one choice: a Satellite basemap says itself whether it has
/// labels.
[[nodiscard]] BasemapChoice read_basemap(SettingsReader& reader) {
  const BasemapChoice defaults;
  const auto basemap = reader.read(basemap_key, defaults.basemap());
  return BasemapChoice{
      basemap, reader.read(satellite_labels_key, defaults.satellite_labels())};
}

/// The record the four keys hold: none without a time; a release only with
/// both its version and its page; an ETag only with the release it
/// validated (sent without one, a 304 would confirm a release nobody knows).
[[nodiscard]] std::optional<UpdateRecord> read_update_record(
    SettingsReader& reader) {
  const auto checked =
      reader.read(update_checked_key, std::optional<core::Time>{});
  auto etag = reader.read(update_etag_key, std::optional<fetch::EntityTag>{});
  const auto latest =
      reader.read(update_latest_key, std::optional<core::VersionNumber>{});
  auto url = reader.read(update_url_key, std::optional<std::string>{});
  if (not checked) {
    return std::nullopt;
  }
  std::optional<KnownRelease> release;
  if (latest and url) {
    release = KnownRelease{.version = *latest, .url = *std::move(url)};
  }
  if (not release) {
    etag.reset();
  }
  return UpdateRecord{
      .checked = *checked, .etag = std::move(etag), .latest = release};
}

}  // namespace

std::vector<TileCacheMiB> tile_cache_menu(TileCacheMiB current) {
  std::vector<TileCacheMiB> menu = core::to_vector(
      tile_cache_presets_mib | std::views::transform([](std::int32_t mib) {
        return *TileCacheMiB::make(mib);
      }));
  const auto at =
      std::ranges::lower_bound(menu, current.mib(), {}, &TileCacheMiB::mib);
  if (at == menu.end() or *at != current) {
    menu.insert(at, current);
  }
  return menu;
}

LenientRead<std::vector<SavedStation>> SavedStationList::read(
    std::string_view text) const {
  LenientRead<std::vector<SavedStation>> read;
  for (const auto part : std::views::split(text, ',')) {
    const std::string_view entry = core::ascii::trim(std::string_view{part});
    if (entry.empty()) {
      continue;
    }
    std::optional<SavedStation> station = parse_saved_station(entry);
    if (not station) {
      read.dropped.emplace_back(entry);
    } else if (read.value.size() < cap and
               not std::ranges::contains(read.value, *station)) {
      read.value.push_back(*std::move(station));
    }
  }
  return read;
}

std::string SavedStationList::format(
    const std::vector<SavedStation>& stations) const {
  return core::joined(
      stations | std::views::take(static_cast<std::ptrdiff_t>(cap)), ",",
      [](std::string& out, const SavedStation& station) {
        out += format_saved_station(station);
      });
}

LenientRead<std::vector<std::filesystem::path>> RecentFileList::read(
    std::string_view text) const {
  LenientRead<std::vector<std::filesystem::path>> read;
  for (const auto part : std::views::split(text, ',')) {
    const std::string_view entry = core::ascii::trim(std::string_view{part});
    if (entry.empty()) {
      continue;
    }
    std::optional<std::filesystem::path> file = unescaped(entry);
    if (not file or not file->is_absolute()) {
      read.dropped.emplace_back(entry);
    } else if (read.value.size() < cap and
               not std::ranges::contains(read.value, *file)) {
      read.value.push_back(*std::move(file));
    }
  }
  return read;
}

std::string RecentFileList::format(
    const std::vector<std::filesystem::path>& files) const {
  return core::joined(
      files | std::views::take(static_cast<std::ptrdiff_t>(cap)), ",",
      [](std::string& out, const std::filesystem::path& file) {
        std::ranges::for_each(file.u8string(), [&out](char8_t byte) {
          if (stands_for_itself(byte)) {
            out += static_cast<char>(byte);
          } else {
            std::format_to(std::back_inserter(out), "%{:02X}",
                           static_cast<unsigned>(byte));
          }
        });
      });
}

LenientRead<StateList::States> StateList::read(std::string_view text) const {
  LenientRead<States> read;
  for (const auto part : std::views::split(text, ',')) {
    const std::string_view entry = core::ascii::trim(std::string_view{part});
    if (entry.empty()) {
      continue;
    }
    const std::string_view key = entry.substr(1);
    const bool well_formed =
        (entry.front() == '+' or entry.front() == '-') and is_key(key);
    const bool fits =
        read.value.size() < max_state_keys or read.value.contains(key);
    if (not well_formed or not fits) {
      read.dropped.emplace_back(entry);
      continue;
    }
    read.value.insert_or_assign(std::string{key}, entry.front() == '+');
  }
  return read;
}

std::string StateList::format(const States& states) {
  return core::joined(states, ",", [](std::string& out, const auto& state) {
    const auto& [key, on] = state;
    out += on ? '+' : '-';
    out += key;
  });
}

ParsedSettings parse_user_settings(const SettingsEntries& entries) {
  SettingsReader reader{entries};
  const UserSettings defaults;
  const UserSettings settings{
      .preferences =
          {.theme = reader.read(theme_key, defaults.preferences.theme),
           .reduce_motion = reader.read(reduce_motion_key,
                                        defaults.preferences.reduce_motion),
           .updates_enabled = reader.read(updates_enabled_key,
                                          defaults.preferences.updates_enabled),
           .display = {.units = reader.read(units_key,
                                            defaults.preferences.display.units),
                       .zone = reader.read(display_zone_key,
                                           defaults.preferences.display.zone)},
           .basemap = read_basemap(reader),
           .tile_cache =
               reader.read(tile_cache_key, defaults.preferences.tile_cache),
           .hwm_classes =
               {.meters = reader.read(breaks_meters_key,
                                      defaults.preferences.hwm_classes.meters),
                .feet = reader.read(
                    breaks_feet_key, defaults.preferences.hwm_classes.feet)},
           .pairing_tolerance = reader.read(
               pairing_tolerance_key, defaults.preferences.pairing_tolerance)},
      .remembered = {
          .first_run_dismissed = reader.read(
              first_run_dismissed_key, defaults.remembered.first_run_dismissed),
          .side_panel_open = reader.read(side_panel_open_key,
                                         defaults.remembered.side_panel_open),
          .network_groups = reader.read_each(
              network_groups_key, defaults.remembered.network_groups),
          .network_types = reader.read_each(network_types_key,
                                            defaults.remembered.network_types),
          .favorites =
              reader.read_each(favorites_key, defaults.remembered.favorites),
          .recents = reader.read_each(recents_key, defaults.remembered.recents),
          .recent_sessions = reader.read_each(
              recent_sessions_key, defaults.remembered.recent_sessions),
          .camera = reader.read(camera_key, defaults.remembered.camera),
          .last_update_check = read_update_record(reader)}};
  return ParsedSettings{.settings = settings,
                        .problems = std::move(reader).problems()};
}

SettingsEntries serialize_user_settings(const UserSettings& settings) {
  const std::optional<UpdateRecord>& record =
      settings.remembered.last_update_check;
  const std::optional<KnownRelease> latest =
      record.and_then(&UpdateRecord::latest);
  return {
      theme_key.entry(settings.preferences.theme),
      reduce_motion_key.entry(settings.preferences.reduce_motion),
      updates_enabled_key.entry(settings.preferences.updates_enabled),
      units_key.entry(settings.preferences.display.units),
      display_zone_key.entry(settings.preferences.display.zone),
      basemap_key.entry(settings.preferences.basemap.basemap()),
      satellite_labels_key.entry(
          settings.preferences.basemap.satellite_labels()),
      tile_cache_key.entry(settings.preferences.tile_cache),
      breaks_meters_key.entry(settings.preferences.hwm_classes.meters),
      breaks_feet_key.entry(settings.preferences.hwm_classes.feet),
      pairing_tolerance_key.entry(settings.preferences.pairing_tolerance),
      first_run_dismissed_key.entry(settings.remembered.first_run_dismissed),
      side_panel_open_key.entry(settings.remembered.side_panel_open),
      network_groups_key.entry(settings.remembered.network_groups),
      network_types_key.entry(settings.remembered.network_types),
      favorites_key.entry(settings.remembered.favorites),
      recents_key.entry(settings.remembered.recents),
      recent_sessions_key.entry(settings.remembered.recent_sessions),
      camera_key.entry(settings.remembered.camera),
      update_checked_key.entry(
          record.transform([](const UpdateRecord& r) { return r.checked; })),
      update_etag_key.entry(record.and_then(&UpdateRecord::etag)),
      update_latest_key.entry(
          latest.transform([](const KnownRelease& r) { return r.version; })),
      update_url_key.entry(
          latest.transform([](const KnownRelease& r) { return r.url; })),
  };
}

}  // namespace mov::view
