// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "mov/core/enum_table.hpp"
#include "mov/core/unit_system.hpp"

/// How a fetched series is shown, apart from what is fetched
/// (docs/gui-design.md section 4.7): the unit system and the display time
/// zone. Each is a session value seeded from the user's default
/// (`defaults/units`, `defaults/displayZone`; decision 73). Changing either
/// shows the series held again; nothing is fetched.
namespace mov::view {

/// One row of the units menu.
struct UnitSystemRow {
  core::UnitSystem system;
  std::string_view label;
};

/// Metric, then English, indexed by the enumerator.
inline constexpr std::array unit_system_menu{
    UnitSystemRow{.system = core::UnitSystem::metric, .label = "Metric"},
    UnitSystemRow{.system = core::UnitSystem::english, .label = "English"},
};
static_assert(core::indexed_by_enumerator(unit_system_menu,
                                          &UnitSystemRow::system));

enum class ZoneIdError : std::uint8_t {
  empty,
  too_long,
  /// A character outside ASCII letters, digits and `/_+-:`, or a `/` at
  /// either end or next to another.
  invalid_character,
};

/// A time zone id as the tz database names it ("America/Chicago", "UTC",
/// "Etc/GMT+5"), or as Qt names a fixed offset ("UTC-05:00"). Only its
/// spelling is checked here; whether the platform knows the zone is the
/// app's question (QTimeZone), so a well-formed id may name no zone there.
/// Built only by make, which accepts exactly that (no trimming). Held
/// inline, so a ZoneId (and the settings that hold one) copies without
/// allocating or throwing; it orders as its text does (the unused bytes
/// are zero, below every allowed character).
class ZoneId {
 public:
  /// The longest id accepted; the tz database's longest is 32 bytes.
  static constexpr std::size_t max_bytes = 64;

  [[nodiscard]] static constexpr std::expected<ZoneId, ZoneIdError> make(
      std::string_view text) {
    if (text.empty()) {
      return std::unexpected{ZoneIdError::empty};
    }
    if (text.size() > max_bytes) {
      return std::unexpected{ZoneIdError::too_long};
    }
    if (not std::ranges::all_of(text, allowed) or not well_slashed(text)) {
      return std::unexpected{ZoneIdError::invalid_character};
    }
    return ZoneId{text};
  }

  [[nodiscard]] constexpr std::string_view view() const& noexcept {
    return {bytes_.data(), size_};
  }
  std::string_view view() const&& = delete;

  friend constexpr auto operator<=>(const ZoneId&, const ZoneId&) = default;

 private:
  /// `text` passed make's checks.
  explicit constexpr ZoneId(std::string_view text) noexcept
      : size_{static_cast<std::uint8_t>(text.size())} {
    std::ranges::copy(text, bytes_.begin());
  }

  /// An ASCII letter or digit, or one of `/_+-:`.
  [[nodiscard]] static constexpr bool allowed(char c) noexcept {
    constexpr std::string_view punctuation = "/_+-:";
    return (c >= 'A' and c <= 'Z') or (c >= 'a' and c <= 'z') or
           (c >= '0' and c <= '9') or punctuation.contains(c);
  }
  /// No `/` at either end or next to another.
  [[nodiscard]] static constexpr bool well_slashed(
      std::string_view text) noexcept {
    return not text.starts_with('/') and not text.ends_with('/') and
           not text.contains("//");
  }

  std::array<char, max_bytes> bytes_{};
  std::uint8_t size_ = 0;
};
static_assert(std::is_trivially_copyable_v<ZoneId>);

/// The platform's zone, whatever it is when the series is shown.
struct SystemZone {
  friend constexpr auto operator<=>(SystemZone, SystemZone) = default;
};

/// The display time zone: the system's, or a named one.
using DisplayZone = std::variant<SystemZone, ZoneId>;

/// `a == b`, without std::variant's operator==, which reaches std::get
/// and so may throw as far as clang-tidy's exception-escape can tell; the
/// settings holding a zone are compared in SettingsWriter's destructor.
[[nodiscard]] constexpr bool same_zone(const DisplayZone& a,
                                       const DisplayZone& b) noexcept {
  if (a.index() != b.index()) {
    return false;
  }
  if (not std::holds_alternative<ZoneId>(a)) {
    return true;
  }
  return *std::get_if<ZoneId>(&a) == *std::get_if<ZoneId>(&b);
}

/// The unit system and the display time zone. The default is the user
/// default's default: metric, in the system's zone (docs/gui-design.md
/// section 4.10).
struct DisplayChoice {
  core::UnitSystem units = core::UnitSystem::metric;
  DisplayZone zone = SystemZone{};
  friend constexpr bool operator==(const DisplayChoice& a,
                                   const DisplayChoice& b) noexcept {
    return a.units == b.units and same_zone(a.zone, b.zone);
  }
};

/// The zone menu's rows from the zone ids the platform knows (built once,
/// on a worker: docs/gui-design.md section 4.7): the system zone first,
/// then UTC when the platform knows it, then every other id in byte order,
/// each once. An id that is not a ZoneId is left out.
[[nodiscard]] std::vector<DisplayZone> zone_menu(
    std::span<const std::string> available);

/// The row of `zone` in `menu`; nullopt when the menu lacks it (a named
/// zone before the menu is built, or one the platform does not know).
[[nodiscard]] std::optional<std::size_t> zone_row(
    std::span<const DisplayZone> menu, const DisplayZone& zone);

/// A zone's label: its id, or "System (<system_id>)" for the system zone.
[[nodiscard]] std::string zone_label(const DisplayZone& zone,
                                     std::string_view system_id);

}  // namespace mov::view
