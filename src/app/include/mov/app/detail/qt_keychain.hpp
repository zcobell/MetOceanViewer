// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How the QtKeychain backend reads QtKeychain's errors (qt_keychain.cpp,
// docs/gui-design.md §4.12, decision 94). Here, not in a public header,
// because it names QtKeychain's types: only mov_app and its tests see
// QtKeychain.

#include <qt6keychain/keychain.h>

#include <array>
#include <cstdint>
#include <string_view>

#include "mov/app/detail/keychain.hpp"

namespace mov::app::detail {

enum class KeychainPlatform : std::uint8_t { linux_desktop, apple, windows };

inline constexpr KeychainPlatform this_platform =
#if defined(__APPLE__)
    KeychainPlatform::apple;
#elif defined(_WIN32)
    KeychainPlatform::windows;
#else
    KeychainPlatform::linux_desktop;
#endif

/// Whether a Linux job's error message says no Secret Service could be
/// reached at all: there is no session bus ("Could not connect: ..." from
/// GIO, "Cannot autolaunch D-Bus ..."), or nothing on it owns or can
/// activate org.freedesktop.secrets (D-Bus's ServiceUnknown or
/// NameHasNoOwner, by name or, as libsecret passes it on, by dbus-daemon's
/// text). QtKeychain reports each as OtherError, with that message. The
/// D-Bus names and dbus-daemon's text are never translated; GIO's two
/// messages are, so under a translated GLib a missing bus is `failed`
/// (nothing saved), not `unavailable`.
[[nodiscard]] constexpr bool secret_service_unreachable(
    std::string_view message) noexcept {
  constexpr std::array<std::string_view, 5> signs{
      "org.freedesktop.DBus.Error.ServiceUnknown",
      "org.freedesktop.DBus.Error.NameHasNoOwner",
      // dbus-daemon's own ServiceUnknown text, as libsecret passes it on
      // (the error name stripped).
      "org.freedesktop.secrets was not provided by any .service files",
      "Could not connect: ",
      "Cannot autolaunch D-Bus",
  };
  for (const std::string_view sign : signs) {
    if (message.find(sign) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

/// The status of a finished job (decision 94): NoBackendAvailable and
/// NotImplemented are unavailable; OtherError is unavailable only on Linux
/// when no Secret Service could be reached (secret_service_unreachable),
/// and failed otherwise (on macOS and Windows always); the two
/// access-denied codes are refused; CouldNotDeleteEntry is failed.
[[nodiscard]] constexpr KeychainStatus keychain_status(
    QKeychain::Error error, std::string_view message,
    KeychainPlatform platform) noexcept {
  switch (error) {
    case QKeychain::NoError:
      return KeychainStatus::ok;
    case QKeychain::EntryNotFound:
      return KeychainStatus::not_found;
    case QKeychain::AccessDeniedByUser:
    case QKeychain::AccessDenied:
      return KeychainStatus::refused;
    case QKeychain::NoBackendAvailable:
    case QKeychain::NotImplemented:
      return KeychainStatus::unavailable;
    case QKeychain::OtherError:
      return platform == KeychainPlatform::linux_desktop and
                     secret_service_unreachable(message)
                 ? KeychainStatus::unavailable
                 : KeychainStatus::failed;
    case QKeychain::CouldNotDeleteEntry:
      break;
  }
  return KeychainStatus::failed;
}

}  // namespace mov::app::detail
