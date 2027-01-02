// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The user's settings as values, and the file's text in and out
// (docs/gui-design.md §4.10): parse_user_settings and its inverse
// serialize_user_settings, pure functions over the file's key/value
// strings. The app reads and writes the file (QSettings, IniFormat) and
// holds the current UserSettings (app::SettingsStore).
//
// Adding a key (§4.10 lists them):
//  1. a member of Preferences (what the user chose) or Remembered (what
//     the app noticed), with its default as the member's initializer;
//  2. its SettingKey (name and codec) in settings.cpp, read in
//     parse_user_settings and written in serialize_user_settings;
//  3. its rows in tests/view/test_settings.cpp: the round trip of every
//     value and each bad value.

#include <algorithm>
#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/color_scheme.hpp"
#include "mov/view/display.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/type_states.hpp"

namespace mov::view {

/// The settings file as text: each key ("group/name") with its value.
using SettingsEntries = std::map<std::string, std::string, std::less<>>;

/// Why a stored value is not one of the key's values.
enum class ValueFault : std::uint8_t {
  unreadable,    ///< not a value of the key's kind
  out_of_range,  ///< of the key's kind, but outside what the key allows
};

/// A value the file has for a key that is not one of the key's values: the
/// key took its default instead. A missing key is no problem (it takes its
/// default quietly: every key is missing on a first run), so every problem
/// is one the user is told of.
struct SettingProblem {
  std::string key;
  /// The value as the file has it (text from outside: printed through
  /// fetch::printable at the edge).
  std::string value;
  ValueFault fault;
  friend bool operator==(const SettingProblem&,
                         const SettingProblem&) = default;
};

// ---- codecs: one value kind each, text in and out ---------------------------

/// What a codec of T offers.
template <class C, class T>
concept SettingCodec =
    requires(const C& codec, std::string_view text, const T& value) {
      { codec.parse(text) } -> std::same_as<std::expected<T, ValueFault>>;
      { codec.format(value) } -> std::same_as<std::string>;
    };

/// One of a fixed set of values, each stored as its token: exact text, case
/// included. The table names each value once and each token once
/// (checked when the codec is made at compile time).
template <class E, std::size_t N>
  requires std::is_enum_v<E>
class Choice {
 public:
  using Entry = std::pair<E, std::string_view>;

  consteval explicit Choice(std::array<Entry, N> table)
      : table_{std::move(table)} {
    for (std::size_t i = 0; i < N; ++i) {
      for (std::size_t j = i + 1; j < N; ++j) {
        if (table_[i].first == table_[j].first or
            table_[i].second == table_[j].second) {
          throw std::logic_error{
              "a Choice names each value and each token once"};
        }
      }
    }
  }

  [[nodiscard]] constexpr std::expected<E, ValueFault> parse(
      std::string_view text) const {
    const auto it = std::ranges::find(table_, text, &Entry::second);
    if (it == table_.end()) {
      return std::unexpected{ValueFault::unreadable};
    }
    return it->first;
  }

  /// The value's token. A value missing from the table is a bug in the
  /// key's table (each key's tests round-trip every value): the process
  /// ends rather than write a token no reader would take.
  [[nodiscard]] std::string format(E value) const {
    const auto it = std::ranges::find(table_, value, &Entry::first);
    if (it == table_.end()) {
      std::terminate();
    }
    return std::string{it->second};
  }

 private:
  std::array<Entry, N> table_;
};

/// true or false, as QSettings writes a bool.
struct Flag {
  [[nodiscard]] static constexpr std::expected<bool, ValueFault> parse(
      std::string_view text) noexcept {
    if (text == "true") {
      return true;
    }
    if (text == "false") {
      return false;
    }
    return std::unexpected{ValueFault::unreadable};
  }
  [[nodiscard]] static std::string format(bool value) {
    return value ? "true" : "false";
  }
};

/// A decimal integer in [min, max]. Digits that overflow I are out of
/// range; anything but an optional minus and digits is unreadable. format
/// writes a value outside the range as the nearer bound, so what it writes
/// always reads back.
template <std::integral I>
struct IntegerIn {
  I min;
  I max;

  [[nodiscard]] std::expected<I, ValueFault> parse(
      std::string_view text) const noexcept {
    I value{};
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec == std::errc::result_out_of_range) {
      return std::unexpected{ValueFault::out_of_range};
    }
    if (ec != std::errc{} or ptr != end) {
      return std::unexpected{ValueFault::unreadable};
    }
    if (value < min or value > max) {
      return std::unexpected{ValueFault::out_of_range};
    }
    return value;
  }
  [[nodiscard]] std::string format(I value) const {
    return std::to_string(std::clamp(value, min, max));
  }
};

/// What a lenient codec read: the values it could read, and the parts of
/// the text it dropped (each as the file has it).
template <class T>
struct LenientRead {
  T value;
  std::vector<std::string> dropped;
};

/// A codec whose values are lists, which drops what it cannot read and keeps
/// the rest (SettingsReader::read_each), rather than reject the whole value.
template <class C, class T>
concept LenientCodec =
    SettingCodec<C, T> and requires(const C& codec, std::string_view text) {
      { codec.read(text) } -> std::same_as<LenientRead<T>>;
    };

/// An optional value of `Codec`'s kind, stored as an empty text when there
/// is none, so the key is always written: a value that goes away does not
/// leave the old one in the file.
template <class T, SettingCodec<T> Codec>
struct OrEmpty {
  Codec codec;

  [[nodiscard]] std::expected<std::optional<T>, ValueFault> parse(
      std::string_view text) const {
    if (text.empty()) {
      return std::optional<T>{};
    }
    return codec.parse(text).transform(
        [](T value) { return std::optional<T>{std::move(value)}; });
  }
  [[nodiscard]] std::string format(const std::optional<T>& value) const {
    return value ? codec.format(*value) : std::string{};
  }
};

/// A key of the file: its name ("group/name") and the codec of its values.
/// One per key, used by both the reader and the writer, so the two cannot
/// disagree on either.
template <class T, SettingCodec<T> Codec>
struct SettingKey {
  std::string_view name;
  Codec codec;

  /// The key's entry for `value`.
  [[nodiscard]] std::pair<std::string, std::string> entry(
      const T& value) const {
    return {std::string{name}, codec.format(value)};
  }
};

/// Reads keys out of the file's entries, collecting what it had to default.
class SettingsReader {
 public:
  explicit SettingsReader(const SettingsEntries& entries) noexcept
      : entries_{&entries} {}

  /// The value stored under `key`, or `fallback` (the key's default) when
  /// there is none, or when it is not one of the key's values: a problem.
  /// A lenient codec's key is read with read_each, which reports what it
  /// drops; read() would lose the report.
  template <class T, class Codec>
    requires(not LenientCodec<Codec, T>)
  [[nodiscard]] T read(const SettingKey<T, Codec>& key, T fallback) {
    const auto it = entries_->find(key.name);
    if (it == entries_->end()) {
      return fallback;
    }
    auto parsed = key.codec.parse(it->second);
    if (not parsed) {
      problems_.push_back(SettingProblem{.key = std::string{key.name},
                                         .value = it->second,
                                         .fault = parsed.error()});
      return fallback;
    }
    return *std::move(parsed);
  }

  /// The values stored under `key`, or `fallback` when there is none. The
  /// parts the codec dropped make one problem, which names them all.
  template <class T, LenientCodec<T> Codec>
  [[nodiscard]] T read_each(const SettingKey<T, Codec>& key, T fallback) {
    const auto it = entries_->find(key.name);
    if (it == entries_->end()) {
      return fallback;
    }
    LenientRead<T> read = key.codec.read(it->second);
    if (not read.dropped.empty()) {
      problems_.push_back(
          SettingProblem{.key = std::string{key.name},
                         .value = core::joined(read.dropped, ","),
                         .fault = ValueFault::unreadable});
    }
    return std::move(read.value);
  }

  /// The problems, in the order the keys were read.
  [[nodiscard]] std::vector<SettingProblem> problems() && {
    return std::move(problems_);
  }

 private:
  const SettingsEntries* entries_;
  std::vector<SettingProblem> problems_;
};

// ---- the user's settings ----------------------------------------------------

/// The most the map's tile cache may hold, in MiB (decisions 86, 98): min
/// to max. The top is the most MapLibre Native Qt can take: it parses
/// `maplibre.cache.size`, in bytes, with QString::toInt
/// (src/location/qt_mapping_engine.cpp at c3485f3a), and refuses 2 GiB or
/// more for MapLibre's 50 MiB default. No other value can be made, so
/// bytes() always fits the plugin.
class TileCacheMiB {
 public:
  static constexpr std::int32_t min = 64;
  static constexpr std::int32_t max = 2047;

  /// `mib` MiB, or ValueFault::out_of_range outside min to max.
  [[nodiscard]] static constexpr std::expected<TileCacheMiB, ValueFault> make(
      std::int64_t mib) noexcept {
    if (mib < min or mib > max) {
      return std::unexpected{ValueFault::out_of_range};
    }
    return TileCacheMiB{static_cast<std::int32_t>(mib)};
  }

  [[nodiscard]] constexpr std::int32_t mib() const noexcept { return mib_; }
  /// In bytes: the plugin's `maplibre.cache.size`, at most 2^31 - 1.
  [[nodiscard]] constexpr std::int64_t bytes() const noexcept {
    constexpr std::int64_t mebibyte = std::int64_t{1} << 20;
    return std::int64_t{mib_} * mebibyte;
  }

  friend constexpr bool operator==(TileCacheMiB, TileCacheMiB) = default;

 private:
  explicit constexpr TileCacheMiB(std::int32_t mib) noexcept : mib_{mib} {}

  std::int32_t mib_;
};
static_assert(TileCacheMiB::make(TileCacheMiB::max)->bytes() <=
              std::numeric_limits<std::int32_t>::max());

/// `map/tileCacheMiB`'s codec: a decimal integer TileCacheMiB::make takes.
struct TileCacheSize {
  [[nodiscard]] static std::expected<TileCacheMiB, ValueFault> parse(
      std::string_view text) noexcept {
    return IntegerIn<std::int64_t>{.min = TileCacheMiB::min,
                                   .max = TileCacheMiB::max}
        .parse(text)
        .and_then(TileCacheMiB::make);
  }
  [[nodiscard]] static std::string format(TileCacheMiB size) {
    return std::to_string(size.mib());
  }
};

/// `defaults/pairingToleranceMeters`' codec: a decimal integer that
/// PairingTolerance::make takes.
struct PairingToleranceSize {
  [[nodiscard]] static std::expected<PairingTolerance, ValueFault> parse(
      std::string_view text) noexcept {
    return IntegerIn<std::int64_t>{.min = PairingTolerance::min,
                                   .max = PairingTolerance::max}
        .parse(text)
        .and_then([](std::int64_t meters)
                      -> std::expected<PairingTolerance, ValueFault> {
          const auto tolerance = PairingTolerance::make(meters);
          return tolerance
                     ? std::expected<PairingTolerance, ValueFault>{*tolerance}
                     : std::unexpected{ValueFault::out_of_range};
        });
  }
  [[nodiscard]] static std::string format(PairingTolerance tolerance) {
    return std::to_string(tolerance.meters());
  }
};

/// `state/favorites` and `state/recents`' codec (docs/gui-design.md §4.8):
/// saved stations separated by commas (an id has none), at most `cap`, each
/// once. Reading drops an entry that names no station (parse_saved_station)
/// and keeps the rest, in order; past `cap`, and a repeat, are left out
/// with no problem.
struct SavedStationList {
  std::size_t cap;

  [[nodiscard]] LenientRead<std::vector<SavedStation>> read(
      std::string_view text) const;
  /// read(text)'s stations: never fails.
  [[nodiscard]] std::expected<std::vector<SavedStation>, ValueFault> parse(
      std::string_view text) const {
    return read(text).value;
  }
  /// The first `cap` stations.
  [[nodiscard]] std::string format(
      const std::vector<SavedStation>& stations) const;
};

/// The most session files the settings keep.
inline constexpr std::size_t recent_sessions_cap = 10;

/// `state/recentSessions`' codec: absolute paths separated by commas, at most
/// `cap`, each once. A path is written as its bytes (on Windows: its UTF-8),
/// each that is no printable ASCII, and the comma, the space and the percent
/// sign, as "%2C". So it comes back as it was, whatever its name holds.
/// Reading drops what is no such path and keeps the rest, in order.
struct RecentFileList {
  std::size_t cap;

  [[nodiscard]] LenientRead<std::vector<std::filesystem::path>> read(
      std::string_view text) const;
  /// read(text)'s files: never fails.
  [[nodiscard]] std::expected<std::vector<std::filesystem::path>, ValueFault>
  parse(std::string_view text) const {
    return read(text).value;
  }
  /// The first `cap` files.
  [[nodiscard]] std::string format(
      const std::vector<std::filesystem::path>& files) const;
};

/// The codec of `state/networkGroups` (decision 113: the Data panel's groups
/// the user opened or closed) and `state/networkTypes` (decision 122: the
/// station types' switches): keys separated by commas, each after "+" (open,
/// on) or "-" (closed, off): "+region:europe,-network:ndbc". Reading drops an
/// entry that is not a sign and an `is_key`, and those past max_state_keys
/// different keys (state_key.hpp), and keeps the rest; a key given twice
/// keeps its last state.
struct StateList {
  using States = std::map<std::string, bool, std::less<>>;

  /// Whether a key can be this list's: is_group_key, is_type_key.
  bool (*is_key)(std::string_view) noexcept;

  [[nodiscard]] LenientRead<States> read(std::string_view text) const;
  /// read(text)'s states: never fails.
  [[nodiscard]] std::expected<States, ValueFault> parse(
      std::string_view text) const {
    return read(text).value;
  }
  [[nodiscard]] static std::string format(const States& states);
};

/// The tile cache sizes Settings offers, in MiB, smallest first: each one
/// TileCacheMiB takes.
inline constexpr std::array<std::int32_t, 6> tile_cache_presets_mib{
    64, 256, 512, 1024, 1536, TileCacheMiB::max};
static_assert(std::ranges::is_sorted(tile_cache_presets_mib));
static_assert(tile_cache_presets_mib.front() >= TileCacheMiB::min and
              tile_cache_presets_mib.back() <= TileCacheMiB::max);

/// The sizes a picker lists: the presets, smallest first, with `current`
/// in its place among them when it is none of them (a size written in the
/// file by hand), so the picker always shows the size in use.
[[nodiscard]] std::vector<TileCacheMiB> tile_cache_menu(TileCacheMiB current);

/// The classes that a new layer of high-water marks starts with, one set for
/// each unit a file may be in ("Use for new layers").
struct HwmClassDefaults {
  /// None: core::ErrorClasses' own for that unit.
  std::optional<core::ErrorClasses> meters;
  std::optional<core::ErrorClasses> feet;

  /// Those of a file whose heights are in `unit`.
  [[nodiscard]] core::ErrorClasses for_unit(core::MarkUnit unit) const {
    return (unit == core::MarkUnit::foot ? feet : meters)
        .value_or(core::ErrorClasses::defaults(unit));
  }
  /// Those of `unit` are `classes` from now on; none are stored for
  /// core::ErrorClasses' own.
  void set(core::MarkUnit unit, const core::ErrorClasses& classes) {
    (unit == core::MarkUnit::foot ? feet : meters) =
        classes == core::ErrorClasses::defaults(unit) ? std::nullopt
                                                      : std::optional{classes};
  }
  friend bool operator==(const HwmClassDefaults&,
                         const HwmClassDefaults&) = default;
};

/// What the user chose. Each member's initializer is its key's default.
struct Preferences {
  /// `appearance/theme`: light, dark, or the system's scheme (decision 49;
  /// docs/gui-design.md §6.2).
  ThemePreference theme = ThemePreference::system;
  /// `appearance/reduceMotion`: nothing moves (decision 147;
  /// docs/gui-design.md §6.7).
  bool reduce_motion = false;
  /// `updates/enabled`: check for a new release (on from the first launch,
  /// decision 76).
  bool updates_enabled = true;
  /// `defaults/units` (`metric`, `english`) and `defaults/displayZone`
  /// (`System`, or a time zone id): the units and display zone, one
  /// setting applied at once (decision 120; docs/gui-design.md §4.7); the
  /// keys keep the names they were written under. Metric, in the system's
  /// zone.
  DisplayChoice display{};
  /// `map/basemap`: the basemap the user picked for both themes, or none:
  /// the theme's (decision 61, resolve_basemap). `map/satelliteLabels`:
  /// whether Satellite has labels when it is picked next; where `map/basemap`
  /// is a Satellite one already, that says it (decision 162).
  BasemapChoice basemap;
  /// `map/tileCacheMiB`: the most the map's tile cache may hold (1 GiB by
  /// default, decision 98). Read when the map is made, so a change takes
  /// effect at the next start.
  TileCacheMiB tile_cache = *TileCacheMiB::make(1024);
  /// `defaults/hwmBreaksMeters` and `defaults/hwmBreaksFeet`.
  HwmClassDefaults hwm_classes{};
  /// `defaults/pairingToleranceMeters`: a new session starts with it.
  PairingTolerance pairing_tolerance = PairingTolerance::standard();
  friend bool operator==(const Preferences&, const Preferences&) = default;
};

/// The latest release the update check heard of (docs/gui-design.md
/// §4.11): newer than the running version or not.
struct KnownRelease {
  /// `state/updates/latest`: as core::to_string writes it.
  core::VersionNumber version;
  /// `state/updates/url`: its page, which starts with
  /// io::wire::github::release_page_prefix (the only page the app opens).
  std::string url;
  friend bool operator==(const KnownRelease&, const KnownRelease&) = default;
};

/// The update check's last answer (`state/updates/*`): when it came, the
/// ETag it carried (the next check's If-None-Match) and the release it
/// named. A check that got no answer (CheckSkipped) changes none of it; a
/// 304 (NotModified) only the time.
struct UpdateRecord {
  /// `state/updates/checked`, RFC 3339 in UTC.
  core::Time checked;
  /// `state/updates/etag`; empty in the file when the answer had none.
  std::optional<fetch::EntityTag> etag;
  /// None when the record has no release (a file that lost it).
  std::optional<KnownRelease> latest;
  friend bool operator==(const UpdateRecord&, const UpdateRecord&) = default;
};

/// What the app noticed (the last camera, recents, dismissed notes), kept
/// in a group of the file apart from the preferences.
struct Remembered {
  /// `state/firstRunDismissed`: the user closed the first-run card
  /// (docs/gui-design.md §6.6), which then never shows again.
  bool first_run_dismissed = false;
  /// `state/sidePanelOpen`: the side panel (the shell's drawer) was open
  /// when the user last left it (decision 104). Closed at first, so the
  /// map has the space.
  bool side_panel_open = false;
  /// `state/networkGroups`: the Data panel's groups (regions, networks) the
  /// user opened or closed (decision 113); the others have their default.
  GroupStates network_groups = {};
  /// `state/networkTypes`: every station type's switch in the Data panel as
  /// the user last had it (decision 122), written from the first run on;
  /// empty before it. A type the map lacks has its default.
  TypeStates network_types = {};
  /// `state/favorites`: the user's favorite stations, in the order they
  /// were added, at most favorites_cap (§4.8). Kept as the user left them,
  /// whether or not a catalog has them.
  std::vector<SavedStation> favorites = {};
  /// `state/recents`: the stations selected last, most recent first, at
  /// most recents_cap.
  std::vector<SavedStation> recents = {};
  /// `state/recentSessions`: the session files opened or saved last, most
  /// recent first, at most recent_sessions_cap. One that is gone stays in it:
  /// its disk may come back.
  std::vector<std::filesystem::path> recent_sessions = {};
  /// `state/camera`: where the map looked when it last settled
  /// (docs/gui-design.md §5.6), as "lat,lon,zoom level"; the map opens
  /// there. The home view at first.
  CameraPosition camera = home_camera();
  /// The update check's last answer; none before the first. Its keys are
  /// always written (empty for none), so a value that goes away does not
  /// stay in the file.
  std::optional<UpdateRecord> last_update_check = std::nullopt;
  friend bool operator==(const Remembered&, const Remembered&) = default;
};

/// Every value that stays with the user, not with a session (§4.10).
struct UserSettings {
  Preferences preferences;
  Remembered remembered;
  friend bool operator==(const UserSettings&, const UserSettings&) = default;
};

/// The settings a file holds, with each value it had that was rejected.
struct ParsedSettings {
  UserSettings settings;
  std::vector<SettingProblem> problems;
};

/// Keys an earlier version wrote that this one no longer reads: the
/// settings file removes them as it writes, and parse_user_settings ignores
/// them, as it does any key it does not know.
/// - `state/tileCacheClearPending`: a mark for the next start to clear the
///   tile cache. Clear acts at once (decision 103), so a leftover mark clears
///   nothing.
inline constexpr std::array<std::string_view, 1> retired_setting_keys{
    "state/tileCacheClearPending"};

/// The settings in `entries`: each key's value, or its default when the key
/// is missing or its value rejected (a problem). Keys it does not know (a
/// newer version's) are ignored.
[[nodiscard]] ParsedSettings parse_user_settings(
    const SettingsEntries& entries);

/// Every key of `settings` with its value as text: what
/// parse_user_settings reads back as `settings`, with no problem.
[[nodiscard]] SettingsEntries serialize_user_settings(
    const UserSettings& settings);

}  // namespace mov::view
