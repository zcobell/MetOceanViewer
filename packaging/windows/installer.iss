; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (c) 2026 Zach Cobell
;
; Sections the CPack INNOSETUP generator does not write, included through
; CPACK_INNOSETUP_EXTRA_SCRIPTS (installer.cmake).

; An upgrade replaces the deployed tree instead of adding to it: a file the
; new version no longer ships (a Qt DLL, a plugin, a QML module, proj.db, a
; license notice) must not stay behind and be loaded or read beside the new
; ones. Only where our own uninstaller is registered for {app}: /DIR= may name
; any directory, whose bin and share are not ours to delete.
[InstallDelete]
Type: filesandordirs; Name: "{app}\bin"; Check: ReplacesOurInstall
Type: filesandordirs; Name: "{app}\plugins"; Check: ReplacesOurInstall
Type: filesandordirs; Name: "{app}\qml"; Check: ReplacesOurInstall
Type: filesandordirs; Name: "{app}\share"; Check: ReplacesOurInstall

; The session's file type (.movs): a ProgID, as Microsoft
; recommends, which the extension names as its default. Only for the user, as
; the rest of the install (installer.cmake); ChangesAssociations=yes makes
; Explorer pick it up. The keys are repeated in packaging/smoke-test.sh,
; which checks them.
;
;
; MetOceanViewer 4's session (.mvs) has a ProgID of its own, which is only
; offered under "Open with": the default of .mvs is never set here, for
; MetOceanViewer 4 may be installed beside this and have it.
;
; The last entry only deletes: early test builds of v5 offered the ProgID of
; .movs for .mvs.
[Registry]
Root: HKCU; Subkey: "Software\Classes\.movs"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer.Session"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\.movs\OpenWithProgids"; ValueType: string; ValueName: "MetOceanViewer.Session"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer session"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\metoceanviewer.exe,0"
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\metoceanviewer.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.LegacySession"; ValueType: string; ValueName: ""; ValueData: "MetOceanViewer 4 session"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.LegacySession\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\metoceanviewer.exe,0"
Root: HKCU; Subkey: "Software\Classes\MetOceanViewer.LegacySession\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\metoceanviewer.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.mvs"; ValueType: none; Flags: uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\.mvs\OpenWithProgids"; ValueType: string; ValueName: "MetOceanViewer.LegacySession"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\.mvs\OpenWithProgids"; ValueType: none; ValueName: "MetOceanViewer.Session"; Flags: deletevalue dontcreatekey uninsdeletekeyifempty

; Last: up to the next section everything is Pascal, a line like this one too.
[Code]
function ReplacesOurInstall: Boolean;
var
  Previous: String;
begin
  Result :=
    RegQueryStringValue(HKCU,
      'Software\Microsoft\Windows\CurrentVersion\Uninstall\io.github.zcobell.metoceanviewer_is1',
      'Inno Setup: App Path', Previous) and
    SameText(RemoveBackslashUnlessRoot(Previous),
      RemoveBackslashUnlessRoot(ExpandConstant('{app}')));
end;
