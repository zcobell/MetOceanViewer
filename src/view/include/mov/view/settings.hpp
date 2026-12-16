// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The user's settings as values, and the file's text in and out
// (docs/gui-design.md §4.10): parse_user_settings and its inverse
// serialize_user_settings, pure functions over the file's key/value
// strings. The app reads and writes the file (QSettings, IniFormat) and
// holds the current UserSettings (app::SettingsStore).
//
// Adding a key (each by the work package that first reads it, §4.10;
// G5 added updates/enabled, so that the store and writer have a key):
//  1. a member of Preferences (what the user chose) or Remembered (what
//     the app noticed), with its default as the member's initializer;
//  2. one reader.read(...) in parse_user_settings and one entry in
//     serialize_user_settings (settings.cpp), with a codec below;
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
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace mov::view {

/// The settings file as text: each key ("group/name") with its value.
using SettingsEntries = std::map<std::string, std::string, std::less<>>;

/// Why a stored value is not one of the key's values.
enum class ValueFault : std::uint8_t {
  unreadable,    ///< not a value of the key's kind
  out_of_range,  ///< of the key's kind, but outside what the key allows
};

/// The file has no value for the key: a first run, or a key that this
/// version added. Reported, though nothing is wrong with the file.
struct SettingMissing {
  friend bool operator==(const SettingMissing&,
                         const SettingMissing&) = default;
};

/// The file's value for the key is not one of its values.
struct SettingRejected {
  /// The value as the file has it (text from outside: printed through
  /// fetch::printable at the edge).
  std::string value;
  ValueFault fault;
  friend bool operator==(const SettingRejected&,
                         const SettingRejected&) = default;
};

/// A key whose default was used instead of what the file has.
struct SettingProblem {
  std::string key;
  std::variant<SettingMissing, SettingRejected> what;
  friend bool operator==(const SettingProblem&,
                         const SettingProblem&) = default;
};

/// Whether the user should hear of it: a rejected value, not a missing one
/// (every key is missing on a first run).
[[nodiscard]] constexpr bool worth_telling(
    const SettingProblem& problem) noexcept {
  return std::holds_alternative<SettingRejected>(problem.what);
}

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

  consteval explicit Choice(std::array<Entry, N> table) : table_{table} {
    for (std::size_t i = 0; i < N; ++i) {
      for (std::size_t j = i + 1; j < N; ++j) {
        if (table_[i].first == table_[j].first or
            table_[i].second == table_[j].second) {
          throw "a Choice names each value and each token once";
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
/// range; anything but an optional minus and digits is unreadable.
template <std::integral I>
struct IntegerIn {
  I min;
  I max;

  [[nodiscard]] std::expected<I, ValueFault> parse(
      std::string_view text) const noexcept {
    I value{};
    const char* const end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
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
  [[nodiscard]] static std::string format(I value) {
    return std::to_string(value);
  }
};

/// Reads keys out of the file's entries, collecting what it had to default.
class SettingsReader {
 public:
  explicit SettingsReader(const SettingsEntries& entries) noexcept
      : entries_{&entries} {}

  /// The value stored under `key`, or `fallback` (the key's default) when
  /// there is none or it is not one of the key's values; that is then a
  /// problem.
  template <class T, SettingCodec<T> Codec>
  [[nodiscard]] T read(std::string_view key, const Codec& codec, T fallback) {
    const auto it = entries_->find(key);
    if (it == entries_->end()) {
      problems_.push_back(
          SettingProblem{.key = std::string{key}, .what = SettingMissing{}});
      return fallback;
    }
    auto parsed = codec.parse(it->second);
    if (not parsed) {
      problems_.push_back(SettingProblem{
          .key = std::string{key},
          .what =
              SettingRejected{.value = it->second, .fault = parsed.error()}});
      return fallback;
    }
    return *std::move(parsed);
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

/// What the user chose. Each member's initializer is its key's default.
struct Preferences {
  /// `updates/enabled`: check for a new release (on from the first launch,
  /// decision 76).
  bool updates_enabled = true;
  friend bool operator==(const Preferences&, const Preferences&) = default;
};

/// What the app noticed (the last camera, recents, dismissed notes), kept
/// in a group of the file apart from the preferences.
struct Remembered {
  friend bool operator==(const Remembered&, const Remembered&) = default;
};

/// Every value that stays with the user, not with a session (§4.10).
struct UserSettings {
  Preferences preferences;
  Remembered remembered;
  friend bool operator==(const UserSettings&, const UserSettings&) = default;
};

/// The settings a file holds, with each key that took its default.
struct ParsedSettings {
  UserSettings settings;
  std::vector<SettingProblem> problems;
};

/// The settings in `entries`: each key's value, or its default (a
/// problem). Keys it does not know (a newer version's) are ignored.
[[nodiscard]] ParsedSettings parse_user_settings(
    const SettingsEntries& entries);

/// Every key of `settings` with its value as text: what
/// parse_user_settings reads back as `settings`, with no problem.
[[nodiscard]] SettingsEntries serialize_user_settings(
    const UserSettings& settings);

}  // namespace mov::view
