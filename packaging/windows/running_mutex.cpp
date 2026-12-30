// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Tells the installer that MetOceanViewer runs. metoceanviewer.exe and
// metocean-data.exe are both built with this file, so each holds the mutex from
// before main() until Windows closes it with the process, however that ends.
// The installer and the uninstaller look for it (AppMutex in installer.cmake)
// and touch nothing while it is there.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

// Failure is no reason not to start: the installer then only cannot tell.
[[maybe_unused]] const HANDLE running =
    CreateMutexW(nullptr, FALSE, L"MetOceanViewer.Running");

}  // namespace
