// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstdint>

/// The reasons of a macOS quit event (its kAEQuitReason), under the names of
/// Apple's AERegistry.h without their kAE. Written out so that ends_session is
/// tested on every platform; session_end_mac.mm checks them against the header.
///
/// The header lists quit_all, shut_down, restart and really_log_out as the
/// reasons. log_out and the two dialogs are the forms that ask the user first;
/// it has them as events to the login window, and they are taken as reasons
/// too, since nothing else could be meant by them.
namespace mov::ui::mac_quit_reasons {

/// Every application is asked to quit, and the session stays.
inline constexpr std::uint32_t quit_all = 0x71756961;              // 'quia'
inline constexpr std::uint32_t shut_down = 0x73687574;             // 'shut'
inline constexpr std::uint32_t restart = 0x72657374;               // 'rest'
inline constexpr std::uint32_t really_log_out = 0x726c676f;        // 'rlgo'
inline constexpr std::uint32_t log_out = 0x6c6f676f;               // 'logo'
inline constexpr std::uint32_t show_restart_dialog = 0x72727374;   // 'rrst'
inline constexpr std::uint32_t show_shutdown_dialog = 0x7273646e;  // 'rsdn'

inline constexpr std::array session_ends{
    shut_down,           restart, really_log_out, log_out, show_restart_dialog,
    show_shutdown_dialog};

}  // namespace mov::ui::mac_quit_reasons
