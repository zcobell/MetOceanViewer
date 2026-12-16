// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Input for tests/cmake/qt_include/run.cmake (the app case); never compiled.
// What app may include: Qt Core and Qt Concurrent, by class or by module.

#include <QObject>
#include <QString>
#include <QtConcurrent/QtConcurrent>
#include <QtCore/QTimer>
#include <QtCore>
#include <string>

#include "QtCore/qglobal.h"
