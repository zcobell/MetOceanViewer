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

; File types: a ProgID each, as Microsoft recommends. A session (.movs,
; decision 57) is ours, so its extension names our ProgID as its default. A
; MetOceanViewer 4 session (.mvs) is v4's: only an OpenWithProgids entry, which
; offers us without taking the extension over. HKA is HKLM for an
; administrative install and HKCU for a per-user one; ChangesAssociations=yes
; makes Explorer pick it up. The keys are repeated in packaging/smoke-test.sh,
; which checks them (docs/packaging.md, "Keep in sync").
[Registry]
Root: HKA; Subkey: "Software\Classes\.movs"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer.Session"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.movs\OpenWithProgids"; ValueType: string; ValueName: "MetOceanViewer.Session"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.Session"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer session"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\metoceanviewer.exe,0"
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\metoceanviewer.exe"" ""%1"""
Root: HKA; Subkey: "Software\Classes\.mvs\OpenWithProgids"; ValueType: string; ValueName: "MetOceanViewer.LegacySession"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.LegacySession"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer 4 session"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.LegacySession\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\metoceanviewer.exe,0"
Root: HKA; Subkey: "Software\Classes\MetOceanViewer.LegacySession\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\metoceanviewer.exe"" ""%1"""
