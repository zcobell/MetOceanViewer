// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// A NotificationListModel's rows as house Toasts, bound as the toast area
// binds them: each role to the Toast property of its name (required, so
// the model fills them), dismissRequested and actionRequested to the
// model's dismiss and act with the row's index. A stand-in: the package
// that builds the toast area (G9) retargets its tests in
// tests/ui/test_toast.cpp to the area and deletes this probe.
Column {
    id: probe

    required property NotificationListModel notifications

    width: 800
    height: 400
    spacing: Tokens.space2

    Repeater {
        model: probe.notifications

        Toast {
            id: toast

            required property int index
            required kind
            required title
            required body
            required details
            required actions

            onDismissRequested: probe.notifications.dismiss(toast.index)
            onActionRequested: action => probe.notifications.act(toast.index, action)
        }
    }
}
