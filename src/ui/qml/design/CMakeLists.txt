# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewer.Design", the design system (docs/gui-design.md
# §6): the Tokens and Icons singletons, the text controls every text of the
# application is made of (TextLabel, NumberLabel, Icon; the qml_plain_text
# gate, cmake/CheckQmlPlainText.cmake), the house controls on Qt Quick
# Templates (§6.4), and the fonts. The fonts are RESOURCES,
# compiled into the binary, so every package carries them without an install
# rule; mov::ui::register_fonts() (src/ui/fonts.cpp) registers them from
# app_identity::design_fonts_dir. Their sources and licenses:
# fonts/SOURCES.txt. Icons.qml and fonts/MaterialSymbolsRounded.ttf are made
# by tools/subset_icons.py from icons.txt (the icon-font pre-commit hook
# checks them).

# Before qt_add_qml_module, which writes the qmldir.
set_source_files_properties(
    ChoiceOrder.qml
    DevicePixels.qml
    Icons.qml
    ItemTree.qml
    OpenDialogs.qml
    OpenPopups.qml
    QuietFocus.qml
    Tokens.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE
)
# Pieces of the controls, not controls: the module's own files use them,
# importers cannot.
set_source_files_properties(
    ChoiceBar.qml
    ChoiceButton.qml
    Divider.qml
    IndicatorLabel.qml
    PopupCount.qml
    PROPERTIES QT_QML_INTERNAL_TYPE TRUE
)

# MOV_BUNDLED_FONTS: src/ui/CMakeLists.txt, which also gives register_fonts()
# the list.
list(TRANSFORM MOV_BUNDLED_FONTS PREPEND "fonts/" OUTPUT_VARIABLE font_resources)

qt_add_library(mov_ui_design STATIC)
qt_add_qml_module(
    mov_ui_design
    URI ${MOV_DESIGN_QML_MODULE_URI}
    VERSION 1.0
    # The directory must end in the module's URI path for qmllint to resolve
    # it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/${MOV_DESIGN_QML_MODULE_PATH}"
    QML_FILES
        Button.qml
        CalendarField.qml
        Card.qml
        CardMotion.qml
        ChartPalette.qml
        CheckBox.qml
        ChoiceBar.qml
        ChoiceButton.qml
        ChoiceList.qml
        ChoiceOrder.qml
        ChoiceRow.qml
        Chip.qml
        CountBadge.qml
        DashedOutline.qml
        DateField.qml
        DevicePixels.qml
        DialogFrame.qml
        Divider.qml
        Elevation.qml
        FieldBackground.qml
        FieldButton.qml
        FocusRing.qml
        FocusScroller.qml
        Icon.qml
        IconButton.qml
        Icons.qml
        IndicatorLabel.qml
        ItemTree.qml
        Leaving.qml
        Menu.qml
        MenuField.qml
        MenuRow.qml
        MapPalette.qml
        MenuSeparator.qml
        ModalHost.qml
        MonthCalendar.qml
        NumberLabel.qml
        OpenDialogs.qml
        OpenPopups.qml
        PickerField.qml
        Popover.qml
        PopupMotion.qml
        PopupCount.qml
        ProgressBar.qml
        QuietFocus.qml
        Rail.qml
        RailTab.qml
        RaisedSurface.qml
        RowBackground.qml
        SearchField.qml
        ScrollMark.qml
        SegmentedControl.qml
        StateLayer.qml
        SwatchMenu.qml
        TextField.qml
        TextLabel.qml
        Toast.qml
        Toggle.qml
        Tokens.qml
        ToolTip.qml
    RESOURCES ${font_resources}
    SOURCES ownership.hpp pinch_stop.hpp
)
# The generated type registrations include these headers by their file names.
target_include_directories(mov_ui_design PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# One link per import (QtQuick, QtQuick.Templates, QtQuick.Effects), for
# qmlcachegen and qmllint.
target_link_libraries(mov_ui_design PRIVATE Qt6::Qml Qt6::Quick Qt6::QuickTemplates2 Qt6::QuickEffects)
mov_enforce_layer(mov_ui_design ui)
mov_enforce_layer(mov_ui_designplugin ui)
