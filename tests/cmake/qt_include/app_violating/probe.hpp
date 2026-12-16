// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Input for tests/cmake/qt_include/run.cmake (the app case); never compiled.
// Every module-qualified include of a module other than QtCore and
// QtConcurrent, including ones no list names (QtQmlModels) and a name that
// only starts with an allowed one (QtCoreXyz).

#include <QtCoreXyz/qthing.h>
#include <QtQmlIntegration/qqmlintegration.h>
#include <QtQuick/private/qquickitem_p.h>

#include <QtGui/QColor>
#include <QtQml>
#include <QtQmlModels/QQmlObjectModel>

#include "QtLocation/QGeoServiceProvider"
