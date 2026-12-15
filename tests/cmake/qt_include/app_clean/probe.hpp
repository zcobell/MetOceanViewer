// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Input for tests/cmake/qt_include/run.cmake (the app case); never compiled.
// What app may include: Qt Core and Qt Concurrent, by class or by module.
// QtQmlModels is not QtQml: a module name is matched whole.

#include <QObject>
#include <QString>
#include <QtConcurrent/QtConcurrent>
#include <QtCore/QTimer>
#include <QtCore>
#include <QtQmlModels/QQmlObjectModel>
#include <string>
