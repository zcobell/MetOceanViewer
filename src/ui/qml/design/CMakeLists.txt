# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# QML module "MetOceanViewer.Design", the design system (docs/gui-design.md
# §6): for now the Icons singleton and the fonts. The fonts are RESOURCES,
# compiled into the binary, so every package carries them without an install
# rule; mov::ui::register_fonts() (src/ui/fonts.cpp) registers them from
# :/qt/qml/MetOceanViewer/Design/fonts/. Their sources and licenses:
# fonts/SOURCES.txt. Icons.qml and fonts/MaterialSymbolsRounded.ttf are made
# by tools/subset_icons.py from icons.txt (the icon-font pre-commit hook
# checks them).

# Before qt_add_qml_module, which writes the qmldir.
set_source_files_properties(Icons.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(mov_ui_design STATIC)
qt_add_qml_module(
    mov_ui_design
    URI ${MOV_QML_MODULE_URI}.Design
    VERSION 1.0
    # The directory must end in the module's URI path for qmllint to resolve
    # it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/${MOV_QML_MODULE_URI}/Design"
    QML_FILES Icons.qml
    RESOURCES
        fonts/Inter-Regular.ttf
        fonts/Inter-Medium.ttf
        fonts/Inter-SemiBold.ttf
        fonts/MaterialSymbolsRounded.ttf
)
target_link_libraries(mov_ui_design PRIVATE Qt6::Qml)
mov_enforce_layer(mov_ui_design ui)
mov_enforce_layer(mov_ui_designplugin ui)
