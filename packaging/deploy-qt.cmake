# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# Qt deployment of the installed application (macOS: macdeployqt, Windows:
# windeployqt), run at install time by the script mov_install_app() generates
# with qt_generate_deploy_script(), which defines Qt's deploy API and:
#   MOV_DEPLOY_TARGET      the executable target (its QML imports were recorded
#                          at configure time)
#   MOV_DEPLOY_EXECUTABLE  the installed executable (the .app on macOS),
#                          relative to the install prefix
#   MOV_DEPLOY_TOOLS       the command-line tools installed beside it
#                          (metocean-data), relative to the install prefix
#   MOV_DEPLOY_LIBDIR      where the QMapLibre libraries were installed
#   MOV_DEPLOY_PLUGINDIR   the Qt plugin directory of the install
# Relative paths are relative to QT_DEPLOY_PREFIX, the deploy tool's working
# directory.

# The QML modules the application imports (QtQuick, QtQuick.Controls,
# QtLocation, ...) and their plugins.
qt_deploy_qml_imports(TARGET "${MOV_DEPLOY_TARGET}" PLUGINS_FOUND qml_plugins)
# MapLibre.Location comes from vcpkg's tree, found through the import path
# mov_install_app() gives qmlimportscanner.
set(maplibre_qml_plugin ${qml_plugins})
list(FILTER maplibre_qml_plugin INCLUDE REGEX "declarative_maplibre_locationplugin")
if(NOT maplibre_qml_plugin)
    message(FATAL_ERROR "The MapLibre.Location QML module was not deployed: qmlimportscanner did not find it")
endif()

# The deploy tool must also scan the QMapLibre libraries and the maplibre
# plugin, which the executable does not link: they need Qt modules it does not
# use itself (Qt Sql for the tile cache, Qt Location's private API).
file(GLOB maplibre_libraries RELATIVE "${QT_DEPLOY_PREFIX}" "${QT_DEPLOY_PREFIX}/${MOV_DEPLOY_LIBDIR}/*QMapLibre*")
set(scan_libraries "")
foreach(library IN LISTS maplibre_libraries)
    if(library MATCHES "/([^/]+)\\.framework$")
        # A framework's binary is the file named after it, by its real path
        # (Versions/A/<name>, not the symlink at the top): macdeployqt writes
        # the dependencies relative to the path it is given, as
        # @loader_path/.., and dyld resolves @loader_path from the real path.
        # Given the symlink, QMapLibre looked for Qt in
        # QMapLibre.framework/Versions/ and the app did not start.
        file(REAL_PATH "${QT_DEPLOY_PREFIX}/${library}/${CMAKE_MATCH_1}" binary)
        file(RELATIVE_PATH binary "${QT_DEPLOY_PREFIX}" "${binary}")
        list(APPEND scan_libraries "${binary}")
    elseif(library MATCHES "\\.(dll|dylib)$" AND NOT IS_SYMLINK "${QT_DEPLOY_PREFIX}/${library}")
        list(APPEND scan_libraries "${library}")
    endif()
endforeach()
file(
    GLOB maplibre_plugin
    RELATIVE "${QT_DEPLOY_PREFIX}"
    "${QT_DEPLOY_PREFIX}/${MOV_DEPLOY_PLUGINDIR}/geoservices/*maplibre*"
)
if(NOT scan_libraries OR NOT maplibre_plugin)
    message(FATAL_ERROR "QMapLibre is not installed under ${MOV_DEPLOY_LIBDIR} and ${MOV_DEPLOY_PLUGINDIR}/geoservices")
endif()

# The tools need Qt Core, Network (and its TLS plugins) and Concurrent, which
# the application deploys too; scanning them makes that a fact rather than an
# assumption, and makes macdeployqt point them at the bundle's frameworks.
foreach(tool IN LISTS MOV_DEPLOY_TOOLS)
    if(NOT EXISTS "${QT_DEPLOY_PREFIX}/${tool}")
        message(FATAL_ERROR "The command-line tool ${tool} is not installed")
    endif()
endforeach()

qt_deploy_runtime_dependencies(
    EXECUTABLE "${MOV_DEPLOY_EXECUTABLE}"
    ADDITIONAL_EXECUTABLES ${MOV_DEPLOY_TOOLS}
    ADDITIONAL_LIBRARIES ${scan_libraries}
    ADDITIONAL_MODULES ${qml_plugins} ${maplibre_plugin}
    GENERATE_QT_CONF
    # The application has no translations yet, so Qt's own would be half a
    # translation. The MSVC runtime is installed app-local by CMake
    # (InstallRequiredSystemLibraries), not as vc_redist.exe.
    NO_TRANSLATIONS
    NO_COMPILER_RUNTIME
)

# The deploy tools copy every SQL driver; MapLibre needs SQLite only, and the
# others link client libraries (libpq, ODBC, ...) that are not shipped.
file(GLOB sql_drivers "${QT_DEPLOY_PREFIX}/${MOV_DEPLOY_PLUGINDIR}/sqldrivers/*")
foreach(driver IN LISTS sql_drivers)
    get_filename_component(name "${driver}" NAME)
    if(NOT name MATCHES "^(lib)?qsqlite\\.")
        message(STATUS "Removing unused SQL driver ${name}")
        file(REMOVE "${driver}")
    endif()
endforeach()

# macOS: every relative dependency of the MapLibre frameworks must resolve
# inside the bundle; a broken one stops the application at launch (dyld:
# "Library not loaded"), which no test before the package would see.
if(CMAKE_HOST_APPLE)
    foreach(library IN LISTS scan_libraries)
        set(binary "${QT_DEPLOY_PREFIX}/${library}")
        get_filename_component(loader_dir "${binary}" DIRECTORY)
        execute_process(COMMAND otool -L "${binary}" OUTPUT_VARIABLE dependencies COMMAND_ERROR_IS_FATAL ANY)
        string(REGEX MATCHALL "@loader_path/[^ \t\n(]+" relative "${dependencies}")
        foreach(dependency IN LISTS relative)
            string(REPLACE "@loader_path" "${loader_dir}" path "${dependency}")
            if(NOT EXISTS "${path}")
                message(FATAL_ERROR "${library} needs ${dependency}, which is not in the bundle (${path})")
            endif()
        endforeach()
    endforeach()
endif()

# The deploy tools copy every position plugin; the application uses no
# position source, and the NMEA one links Qt Serial Port, which is not
# shipped (macdeployqt: "Cannot resolve rpath @rpath/QtSerialPort...").
file(GLOB position_plugins "${QT_DEPLOY_PREFIX}/${MOV_DEPLOY_PLUGINDIR}/position/*")
foreach(plugin IN LISTS position_plugins)
    get_filename_component(name "${plugin}" NAME)
    message(STATUS "Removing unused position plugin ${name}")
    file(REMOVE "${plugin}")
endforeach()

# Windows: MapLibre renders with OpenGL, and opengl32sw.dll (Mesa llvmpipe) is
# Qt's fallback where the GPU driver has no OpenGL 2. windeployqt copies it
# unless told not to (never pass --no-opengl-sw); say so if Qt lacks it.
if(CMAKE_HOST_WIN32 AND NOT EXISTS "${QT_DEPLOY_PREFIX}/${MOV_DEPLOY_LIBDIR}/opengl32sw.dll")
    message(WARNING "opengl32sw.dll was not deployed: machines without OpenGL 2 drivers cannot draw the map")
endif()
