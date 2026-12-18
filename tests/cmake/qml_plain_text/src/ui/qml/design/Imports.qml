// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin: the design directory builds on
// QtQuick.Templates only.

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.Basic as Basic // rejected: qualified or not
import QtQuick.Controls // rejected

T.Button {}
