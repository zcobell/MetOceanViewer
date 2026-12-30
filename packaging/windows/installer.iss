; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (c) 2026 Zach Cobell
;
; Sections the CPack INNOSETUP generator does not write, included through
; CPACK_INNOSETUP_EXTRA_SCRIPTS (packaging/CMakeLists.txt).

; An upgrade replaces the deployed tree instead of adding to it: a file the
; new version no longer ships (a Qt DLL, a plugin, a QML module, proj.db, a
; license notice) must not stay behind and be loaded or read beside the new
; ones.
[InstallDelete]
Type: filesandordirs; Name: "{app}\bin"
Type: filesandordirs; Name: "{app}\plugins"
Type: filesandordirs; Name: "{app}\qml"
Type: filesandordirs; Name: "{app}\share"

; The session's file type (.movs, decision 57): a ProgID, as Microsoft
; recommends, which the extension names as its default. Only for the user, as
; the rest of the install (installer.cmake); ChangesAssociations=yes makes
; Explorer pick it up. The keys are repeated in packaging/smoke-test.sh,
; which checks them (docs/packaging.md, "Keep in sync").
;
; The last entry only deletes: test builds of v5 before Phase 6 offered the
; same ProgID for MetOceanViewer 4's .mvs, which v5 does not register.
[Registry]
Root: HKCU; Subkey: "Software\Classes\.movs"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer.Session"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\.movs\OpenWithProgids"; ValueType: string; ValueName: "MetOceanViewer.Session"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer session"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\metoceanviewer.exe,0"
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\metoceanviewer.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.mvs\OpenWithProgids"; ValueType: none; ValueName: "MetOceanViewer.Session"; Flags: deletevalue dontcreatekey uninsdeletekeyifempty
