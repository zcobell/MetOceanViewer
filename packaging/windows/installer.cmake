# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# The Windows installer: CPack's INNOSETUP generator and what it writes in the
# script's [Setup] section. Included by packaging/CMakeLists.txt, and by the
# ctest windows_installer_script, which has CPack write the script on any
# system. Needs MOV_APP_NAME, MOV_APP_ID and MOV_PACKAGING_DIR.

set(CPACK_GENERATOR INNOSETUP)
set(CPACK_PACKAGE_EXECUTABLES metoceanviewer "${MOV_APP_NAME}")

# The installer is for the user alone. `lowest` never asks for administrator
# rights, not even an administrator, and makes the user's own what Inno Setup
# shares otherwise: the Start menu ({group}), the desktop and the registry key
# of the uninstaller (HKCU). PrivilegesRequiredOverridesAllowed
# stays out: with it the user could choose an install for all users.
set(CPACK_INNOSETUP_SETUP_PrivilegesRequired lowest)
# %LOCALAPPDATA%\Programs
set(CPACK_INNOSETUP_INSTALL_ROOT "{userpf}")
# No page that asks where: in a directory with other files, those would be
# mixed with ours. (/DIR= still works; see [InstallDelete] in installer.iss.)
set(CPACK_INNOSETUP_SETUP_DisableDirPage ON)

# Neither an upgrade nor an uninstall goes over a running program: both look for
# the mutex of running_mutex.cpp and ask the user to close it, or stop when
# they run silently.
set(CPACK_INNOSETUP_SETUP_AppMutex MetOceanViewer.Running)

# A fixed AppId, so a new version finds the old one and replaces it.
set(CPACK_INNOSETUP_SETUP_AppId "${MOV_APP_ID}")
set(CPACK_INNOSETUP_SETUP_ChangesAssociations ON)
# Windows 10 22H2 (build 19045) or later.
set(CPACK_INNOSETUP_SETUP_MinVersion "10.0.19045")
set(CPACK_INNOSETUP_SETUP_UninstallDisplayIcon "{app}\\bin\\metoceanviewer.exe")
set(CPACK_INNOSETUP_ARCHITECTURE x64)
set(CPACK_INNOSETUP_USE_MODERN_WIZARD ON)
set(CPACK_INNOSETUP_ICON_FILE "${MOV_PACKAGING_DIR}/icons/metoceanviewer.ico")
set(CPACK_INNOSETUP_RUN_EXECUTABLES metoceanviewer)
# What the task "Create a desktop shortcut" makes; CPack offers it, unchecked,
# whether or not anything is named here.
set(CPACK_CREATE_DESKTOP_LINKS metoceanviewer)
set(CPACK_INNOSETUP_EXTRA_SCRIPTS "${MOV_PACKAGING_DIR}/windows/installer.iss")
