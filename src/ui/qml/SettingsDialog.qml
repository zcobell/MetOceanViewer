// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Settings dialog (docs/gui-design.md §4.10): a rail of
// sections at the left, the chosen section's page at the right. Changes
// apply at once and are kept (SettingsStore), but for the tile cache's size,
// which takes effect at the next start. The shell opens it from the brand
// menu, the settings button, its keys and the first-run card's update
// note, at a section by name (openAt).
DialogFrame {
    id: dialog

    required property AppState appState
    // The section shown, by name (one of `sections`); "" for the first.
    // Set by openAt, cleared on close.
    property string section: ""
    // The sections' names, in the rail's order.
    readonly property list<string> sections: ["appearance", "units", "map", "dataSources", "updates", "about"]

    // A release's page or the project's page: the shell opens it.
    // The project's page (Shell.projectUrl).
    required property url projectUrl

    // A page to open in the browser; Shell.openLink checks it.
    signal linkRequested(url link)

    // Opens the dialog at `section` ("" or an unknown name: the first).
    // The one way the shell opens it.
    function openAt(section: string) {
        dialog.section = section;
        rail.currentIndex = Math.max(0, dialog.sections.indexOf(section));
        dialog.open();
    }

    onClosed: dialog.section = ""

    title: qsTr("Settings")
    subtitle: qsTr("Changes apply at once and are kept between sessions")
    glyph: Icons.settings
    bodyPadding: 0

    // A label over its control, with an optional hint under the label.
    component Setting: ColumnLayout {
        id: setting

        required property string label
        property string hint: ""
        default property alias control: holder.data

        Layout.fillWidth: true
        spacing: Tokens.space1

        TextLabel {
            Layout.fillWidth: true
            text: setting.label
            font.weight: Tokens.weightMedium
            // The control below takes this as its name.
            Accessible.ignored: true
        }
        TextLabel {
            Layout.fillWidth: true
            visible: setting.hint !== ""
            text: setting.hint
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
        }
        RowLayout {
            id: holder

            Layout.fillWidth: true
            Layout.topMargin: Tokens.space1
            spacing: Tokens.space2
        }
    }

    // One section's page: its heading and its settings, scrolled when the
    // window is short.
    component Page: Flickable {
        id: page

        required property string heading
        default property alias content: column.data

        clip: true
        contentWidth: page.width
        contentHeight: column.implicitHeight + 2 * Tokens.space6
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: column

            x: Tokens.space6
            y: Tokens.space6
            width: page.width - 2 * Tokens.space6
            spacing: Tokens.space5

            SectionHeading {
                text: page.heading
            }
        }
    }

    // A fixed size, so switching sections never resizes the dialog; a
    // page scrolls when the window is shorter.
    RowLayout {
        implicitWidth: 720
        implicitHeight: 460
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        spacing: 0

        Rail {
            id: rail

            objectName: "settingsRail"
            Layout.alignment: Qt.AlignTop
            Layout.margins: Tokens.space3
            Accessible.name: qsTr("Settings sections")
            onActivated: index => dialog.section = dialog.sections[index]

            RailTab {
                implicitWidth: 92
                glyph: Icons.dark_mode
                text: qsTr("Appearance")
            }
            RailTab {
                implicitWidth: 92
                glyph: Icons.tune
                text: qsTr("Units & time")
            }
            RailTab {
                implicitWidth: 92
                glyph: Icons.map
                text: qsTr("Map")
            }
            RailTab {
                implicitWidth: 92
                glyph: Icons.database
                text: qsTr("Data sources")
            }
            RailTab {
                implicitWidth: 92
                glyph: Icons.system_update
                text: qsTr("Updates")
            }
            RailTab {
                implicitWidth: 92
                glyph: Icons.info
                text: qsTr("About")
            }
        }

        Rectangle {
            Layout.fillHeight: true
            implicitWidth: Tokens.outlineWidth
            color: Tokens.divider
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: rail.currentIndex

            // ---- Appearance ------------------------------------------------
            Page {
                objectName: "appearancePage"
                heading: qsTr("Appearance")

                Setting {
                    label: qsTr("Theme")
                    hint: qsTr("System follows the light or dark setting of your computer.")

                    SegmentedControl {
                        objectName: "themeControl"
                        Accessible.name: qsTr("Theme")
                        model: [qsTr("System"), qsTr("Light"), qsTr("Dark")]
                        currentIndex: dialog.appState.appearance.theme
                        onActivated: index => dialog.appState.appearance.theme = index
                    }
                }
                Setting {
                    label: qsTr("Reduce motion")
                    hint: qsTr("Panels, menus, messages and charts change at once, without animation.")

                    Toggle {
                        id: reduceMotionToggle

                        objectName: "reduceMotionToggle"
                        Accessible.name: qsTr("Reduce motion")
                        checked: dialog.appState.appearance.reduceMotion
                        onToggled: dialog.appState.appearance.reduceMotion = reduceMotionToggle.checked
                    }
                }
            }

            // ---- Units and time --------------------------------------------
            Page {
                objectName: "unitsPage"
                heading: qsTr("Units and time")

                Setting {
                    label: qsTr("Units")
                    hint: qsTr("Applies at once to every station. The menu on the chart's units line changes it too.")

                    SegmentedControl {
                        objectName: "unitsControl"
                        Accessible.name: qsTr("Units")
                        model: dialog.appState.displaySetting.unitNames
                        currentIndex: dialog.appState.displaySetting.unitIndex
                        onActivated: index => dialog.appState.displaySetting.chooseUnits(index)
                    }
                }
                Setting {
                    label: qsTr("Time zone")
                    hint: qsTr("Data are kept in UTC; this changes only how times are shown, at once.")

                    PickerField {
                        objectName: "zonePicker"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Time zone")
                        model: dialog.appState.displaySetting.zoneNames
                        currentIndex: dialog.appState.displaySetting.zoneIndex
                        onActivated: index => dialog.appState.displaySetting.chooseZone(index)
                    }
                }
            }

            // ---- Map -------------------------------------------------------
            Page {
                id: mapPage

                readonly property MapboxSetting mapbox: dialog.appState.mapbox

                objectName: "mapPage"
                heading: qsTr("Map")
                // The token is read the first time the page shows.
                onVisibleChanged: {
                    if (mapPage.visible)
                        mapPage.mapbox.load();
                }

                Connections {
                    target: mapPage.mapbox

                    function onSaved() {
                        mapboxTokenField.clear();
                    }
                }

                Setting {
                    label: qsTr("Map style")

                    PickerField {
                        objectName: "basemapPicker"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Map style")
                        model: dialog.appState.settingsPage.basemapNames
                        currentIndex: dialog.appState.settingsPage.basemapIndex
                        onActivated: index => dialog.appState.settingsPage.chooseBasemap(index)
                    }
                }
                // A Mapbox pick without a usable token (§5.1).
                Setting {
                    objectName: "mapboxFallback"
                    visible: dialog.appState.mapSettings.fallback
                    label: qsTr("The map shows OpenFreeMap")
                    hint: qsTr("Mapbox needs a working access token. Until it has one, the map shows OpenFreeMap in the theme's style.")

                    Button {
                        objectName: "useOpenFreeMapButton"
                        text: qsTr("Use OpenFreeMap")
                        onClicked: dialog.appState.mapSettings.followTheme()
                    }
                }
                Setting {
                    label: qsTr("Tile cache size")
                    hint: qsTr("The most disk space OpenFreeMap's tiles may use. A new size takes effect at the next start.")

                    PickerField {
                        objectName: "tileCachePicker"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Tile cache size")
                        model: dialog.appState.settingsPage.tileCacheNames
                        currentIndex: dialog.appState.settingsPage.tileCacheIndex
                        onActivated: index => dialog.appState.settingsPage.chooseTileCache(index)
                    }
                }
                Setting {
                    id: clearSetting

                    readonly property int clearState: dialog.appState.settingsPage.tileCacheClear

                    label: qsTr("Clear the tile cache")
                    hint: {
                        switch (clearState) {
                        case SettingsPage.Clearing:
                            return qsTr("Clearing the tile cache…");
                        case SettingsPage.Cleared:
                            return qsTr("The tile cache was cleared. Map tiles download again as needed.");
                        case SettingsPage.Failed:
                            return qsTr("The tile cache could not be cleared. Try again, or restart the app.");
                        default:
                            return qsTr("Removes the stored map tiles now; they download again as needed.");
                        }
                    }

                    Button {
                        objectName: "clearTileCacheButton"
                        variant: Button.Danger
                        text: qsTr("Clear now")
                        enabled: clearSetting.clearState !== SettingsPage.Clearing
                        onClicked: dialog.appState.settingsPage.clearTileCache()
                    }
                }
                Setting {
                    label: qsTr("Mapbox access token")
                    hint: qsTr("For the Mapbox styles: a public token (pk.…) from your own Mapbox account, whose terms and pricing apply. Mapbox counts each map tile as a request on it. It is checked with Mapbox, then kept in the system keychain, never in settings or session files. Mapbox's tiles are kept in memory only.")

                    TextField {
                        id: mapboxTokenField

                        objectName: "mapboxTokenField"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("Mapbox access token")
                        placeholderText: qsTr("Paste a token")
                        echoMode: TextInput.Password
                        enabled: !mapPage.mapbox.busy
                        onAccepted: saveMapboxToken.clicked()
                    }
                    Button {
                        id: saveMapboxToken

                        objectName: "saveMapboxTokenButton"
                        text: qsTr("Save")
                        enabled: !mapPage.mapbox.busy && mapboxTokenField.text.length > 0
                        // The field keeps the text until it is stored, so a
                        // refused token can be corrected.
                        onClicked: mapPage.mapbox.save(mapboxTokenField.text)
                    }
                    Button {
                        objectName: "removeMapboxTokenButton"
                        variant: Button.Quiet
                        text: qsTr("Remove")
                        enabled: !mapPage.mapbox.busy && mapPage.mapbox.state !== MapboxSetting.Absent
                        onClicked: mapPage.mapbox.remove()
                    }
                }
                TextLabel {
                    objectName: "mapboxTokenMessage"
                    Layout.fillWidth: true
                    text: mapPage.mapbox.busy ? qsTr("Checking…") : mapPage.mapbox.message
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                }

                // ---- Trial: stations on top of each other (decision 154) ----
                SectionHeading {
                    Layout.topMargin: Tokens.space2
                    text: qsTr("Trial")
                }
                TextLabel {
                    Layout.fillWidth: true
                    text: qsTr("Two ways to pick one of several stations at one place, to compare. One will stay. These two choices last until the app closes.")
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                }
                Setting {
                    label: qsTr("Stations on top of each other")

                    SegmentedControl {
                        objectName: "overlapVersionControl"
                        Accessible.name: qsTr("Stations on top of each other")
                        model: [qsTr("List"), qsTr("Fly-out")]
                        currentIndex: dialog.appState.overlapTrial.version
                        onActivated: index => dialog.appState.overlapTrial.version = index
                    }
                }
                Setting {
                    label: qsTr("Open it on")
                    hint: qsTr("The second click: the first selects the top station. The first click: it opens at once and selects none.")

                    SegmentedControl {
                        objectName: "overlapOpensOnControl"
                        Accessible.name: qsTr("Open it on")
                        model: [qsTr("Second click"), qsTr("First click")]
                        currentIndex: dialog.appState.overlapTrial.opensOn
                        onActivated: index => dialog.appState.overlapTrial.opensOn = index
                    }
                }
            }

            // ---- Data sources ----------------------------------------------
            Page {
                id: dataPage

                readonly property UsgsKeySetting usgsKey: dialog.appState.usgsKey
                readonly property CatalogRefresher refresher: dialog.appState.catalogRefresher

                objectName: "dataSourcesPage"
                heading: qsTr("Data sources")
                // The key is read the first time the page shows.
                onVisibleChanged: {
                    if (dataPage.visible)
                        dataPage.usgsKey.load();
                }

                Setting {
                    label: qsTr("USGS Water Data API key")
                    hint: qsTr("Optional: a key raises the number of USGS requests allowed. It is kept in the system keychain, never in session files.")

                    TextField {
                        id: keyField

                        objectName: "usgsKeyField"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("USGS Water Data API key")
                        placeholderText: qsTr("Paste a new key")
                        echoMode: TextInput.Password
                        enabled: !dataPage.usgsKey.busy
                        onAccepted: saveKey.clicked()
                    }
                    Button {
                        id: saveKey

                        objectName: "saveUsgsKeyButton"
                        text: qsTr("Save")
                        enabled: !dataPage.usgsKey.busy && keyField.text.length > 0
                        onClicked: {
                            if (dataPage.usgsKey.save(keyField.text))
                                keyField.clear();
                        }
                    }
                    Button {
                        objectName: "removeUsgsKeyButton"
                        variant: Button.Quiet
                        text: qsTr("Remove")
                        enabled: !dataPage.usgsKey.busy && dataPage.usgsKey.state !== UsgsKeySetting.Absent
                        onClicked: dataPage.usgsKey.remove()
                    }
                }
                TextLabel {
                    objectName: "usgsKeyMessage"
                    Layout.fillWidth: true
                    // A pending read leaves the field and Save usable: Save
                    // supersedes it.
                    text: dataPage.usgsKey.busy ? qsTr("Working…") : dataPage.usgsKey.reading ? qsTr("Reading…") : dataPage.usgsKey.message
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                }

                Setting {
                    label: qsTr("Station lists")
                    hint: qsTr("Refreshed in the background when over 30 days old.")

                    Button {
                        objectName: "refreshNowButton"
                        glyph: Icons.refresh
                        text: qsTr("Refresh now")
                        visible: !dataPage.refresher.refreshing
                        onClicked: dataPage.refresher.refreshNow()
                    }
                    NumberLabel {
                        objectName: "refreshProgress"
                        visible: dataPage.refresher.refreshing
                        text: dataPage.refresher.progressTotal > 0 ? qsTr("Refreshing… %1 of %2 requests").arg(dataPage.refresher.progressDone).arg(dataPage.refresher.progressTotal) : qsTr("Refreshing…")
                    }
                    Button {
                        objectName: "cancelRefreshButton"
                        variant: Button.Quiet
                        text: qsTr("Cancel")
                        visible: dataPage.refresher.refreshing
                        enabled: !dataPage.refresher.stopping
                        onClicked: dataPage.refresher.cancel()
                    }
                }
                Repeater {
                    model: dataPage.refresher.statusLines

                    TextLabel {
                        id: statusLine

                        required property string modelData

                        Layout.fillWidth: true
                        text: statusLine.modelData
                        color: Tokens.textSecondary
                        wrapMode: Text.Wrap
                    }
                }
            }

            // ---- Updates ---------------------------------------------------
            Page {
                id: updatesPage

                readonly property ReleaseCheck check: dialog.appState.releaseCheck

                objectName: "updatesPage"
                heading: qsTr("Updates")

                Setting {
                    label: qsTr("Check for updates")
                    hint: qsTr("Asks GitHub for the latest release in the background after startup, at most once a day.")

                    Toggle {
                        id: updatesToggle

                        objectName: "updatesToggle"
                        Accessible.name: qsTr("Check for updates")
                        checked: updatesPage.check.enabled
                        onToggled: updatesPage.check.enabled = updatesToggle.checked
                    }
                }
                Setting {
                    label: qsTr("Version %1").arg(updatesPage.check.runningVersion)
                    hint: {
                        switch (updatesPage.check.status) {
                        case ReleaseCheck.UpdateAvailable:
                            return qsTr("Version %1 is available.").arg(updatesPage.check.latestVersion);
                        case ReleaseCheck.Current:
                            return qsTr("Up to date; checked %1.").arg(updatesPage.check.lastChecked.toLocaleString(Qt.locale(), Locale.ShortFormat));
                        default:
                            return qsTr("Not checked yet.");
                        }
                    }

                    Button {
                        objectName: "checkNowButton"
                        glyph: Icons.refresh
                        text: updatesPage.check.checking ? qsTr("Checking…") : qsTr("Check now")
                        enabled: !updatesPage.check.checking
                        onClicked: updatesPage.check.checkNow()
                    }
                    Button {
                        objectName: "downloadUpdateButton"
                        variant: Button.Primary
                        glyph: Icons.download
                        text: qsTr("Download")
                        visible: updatesPage.check.status === ReleaseCheck.UpdateAvailable
                        onClicked: dialog.linkRequested(updatesPage.check.releaseUrl)
                    }
                }
            }

            // ---- About -----------------------------------------------------
            Page {
                objectName: "aboutPage"
                heading: qsTr("About")

                TextLabel {
                    Layout.fillWidth: true
                    text: qsTr("%1 %2").arg(Application.displayName).arg(dialog.appState.releaseCheck.runningVersion)
                    font.pixelSize: Tokens.titleSize
                    font.weight: Tokens.weightSemiBold
                }
                TextLabel {
                    Layout.fillWidth: true
                    text: qsTr("Views water levels, tides, river flows and buoy data from NOAA CO-OPS, USGS and NDBC, and model output beside them.")
                    wrapMode: Text.Wrap
                }
                TextLabel {
                    Layout.fillWidth: true
                    text: qsTr("Copyright © Zach Cobell. Free software under the GNU General Public License, version 3 or later. Bundled fonts keep their own licenses (SIL Open Font License, Apache License 2.0).")
                    color: Tokens.textSecondary
                    wrapMode: Text.Wrap
                }
                Button {
                    objectName: "projectPageButton"
                    variant: Button.Quiet
                    text: qsTr("Project page")
                    onClicked: dialog.linkRequested(dialog.projectUrl)
                }
            }
        }
    }
}
