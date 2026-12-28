// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// A toast (docs/gui-design.md §4.6, §6.4): a pill with the kind's icon,
// the title, the body, a button per action, a Details button when there
// are details, and a Close button; under them, for work under way, its
// progress.
//
//     Toast {
//         kind: Toast.Error
//         title: qsTr("Catalog refresh failed")
//         body: qsTr("NOAA did not answer.")
//         actions: [qsTr("Retry")]
//         onActionRequested: index => ...
//         onDismissRequested: ...
//     }
//
// Its owner may cap its width (`maximumWidth`; the toast area caps it at
// the window's width less the margins, decision 100): the body gives up
// width first and wraps, down to Tokens.toastBodyMinWidth. Then the toast is
// stacked: the body goes under the title, and the buttons of a toast with
// actions under both. The title elides only past that; the buttons always
// show.
//
// It never removes itself: its owner (the toast area, over
// NotificationListModel) does, on dismissRequested and actionRequested.
// Escape inside it asks to dismiss it. It announces itself when it is
// created, and again when its kind or title changes (a progress toast that
// becomes the finished one; not each step of its body): assertively for an
// error, politely otherwise. Created means shown, so its owner must not
// recreate the Toast of a toast already on screen (no model reset, no
// recycling ListView). An AlertMessage to screen readers, named by its title
// and described by its body; its buttons are its children.
T.Control {
    id: control

    // The order of mov::app::Toast::Kind (tests/ui/test_toast.cpp pins
    // it), so that the model's `kind` role binds as it is.
    enum Kind {
        Info,
        Success,
        Warning,
        Error
    }

    property int kind: Toast.Info
    required property string title
    property string body: ""
    // More for whoever asks: shown under the toast by its Details button.
    property string details: ""
    // The actions' labels, in order; actionRequested gives the index.
    property list<string> actions: []
    // Whether the details show.
    property bool expanded: false
    // The widest the toast may be; unbounded unless its owner caps it.
    property real maximumWidth: Number.POSITIVE_INFINITY
    // The fraction done, 0 to 1, of the work the toast is about, shown as
    // a bar; undefined for a toast about no work under way.
    property var progress: undefined
    // It says nothing to screen readers: the picture of one that left.
    property bool silent: false

    signal actionRequested(int index)
    signal dismissRequested

    QtObject {
        id: look

        // The kind's icon: its glyph and its color.
        readonly property var icon: {
            switch (control.kind) {
            case Toast.Info:
                return {
                    glyph: Icons.info,
                    color: Tokens.textAccent
                };
            case Toast.Success:
                return {
                    glyph: Icons.check_circle,
                    color: Tokens.positive
                };
            case Toast.Warning:
                return {
                    glyph: Icons.warning,
                    color: Tokens.warning
                };
            case Toast.Error:
                return {
                    glyph: Icons.error,
                    color: Tokens.danger
                };
            default:
                console.warn(`Toast: no kind ${control.kind}; drawn as Info`);
                return {
                    glyph: Icons.info,
                    color: Tokens.textAccent
                };
            }
        }
        // Asked instead of the body's `visible`, which is false in the picture
        // of a toast that left (Leaving).
        readonly property bool hasBody: control.body !== ""
        // The room beside the icon, under the cap.
        readonly property real lineRoom: control.maximumWidth - control.leftPadding - control.rightPadding - kindIcon.width - head.gap
        // The room the title and the body share on one line with the
        // buttons, and the least they take whole.
        readonly property real inlineRoom: look.lineRoom - buttons.width - head.gap * (look.hasBody ? 2 : 1)
        readonly property real titleNeed: Math.min(titleText.implicitWidth, Tokens.toastTextMaxWidth)
        readonly property real bodyNeed: look.hasBody ? Math.min(bodyText.implicitWidth, Tokens.toastBodyMinWidth) : 0
        readonly property bool stacked: look.inlineRoom < look.titleNeed + look.bodyNeed
        // Details and Close alone stay beside the stacked text.
        readonly property bool buttonsUnder: look.stacked && control.actions.length > 0
        // The room of each line of the stacked text.
        readonly property real stackedRoom: look.lineRoom - (look.buttonsUnder ? 0 : buttons.width + head.gap)
        // What a screen reader says when the toast appears or becomes another.
        readonly property string announcement: control.body === "" ? control.title : qsTr("%1. %2").arg(control.title).arg(control.body)
        // Not while the first values come: they are announced once, together.
        property bool complete: false

        function announce() {
            if (control.silent)
                return;
            control.Accessible.announce(look.announcement, control.kind === Toast.Error ? Accessible.AnnouncementPoliteness.Assertive : Accessible.AnnouncementPoliteness.Polite);
        }
        // Once for all that changes in this turn.
        function changed() {
            if (look.complete)
                Qt.callLater(look.announce);
        }
    }

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    leftPadding: Tokens.space4
    rightPadding: Tokens.space2
    verticalPadding: Tokens.space1

    Accessible.role: Accessible.AlertMessage
    Accessible.name: control.title
    Accessible.description: control.body

    Keys.onEscapePressed: control.dismissRequested()

    onKindChanged: look.changed()
    onTitleChanged: look.changed()
    Component.onCompleted: {
        look.complete = true;
        look.announce();
    }

    contentItem: Column {
        spacing: 0

        // Placed by their own sizes, not by positioners, whose size comes
        // a frame later: the toast is right from its first frame.
        Item {
            id: head

            readonly property real gap: Tokens.space2
            readonly property real textX: kindIcon.width + head.gap
            readonly property real bodyWidth: look.hasBody ? bodyText.width : 0
            readonly property real bodyHeight: look.hasBody ? bodyText.height : 0
            // While stacked: the text's right and bottom.
            readonly property real stackedRight: head.textX + Math.max(titleText.width, head.bodyWidth)
            readonly property real stackedBottom: head.gap + titleText.height + head.bodyHeight

            implicitWidth: {
                if (look.buttonsUnder)
                    return Math.max(head.stackedRight, buttons.width);
                if (look.stacked)
                    return head.stackedRight + head.gap + buttons.width;
                const inlineRight = head.textX + titleText.width + (look.hasBody ? head.gap + bodyText.width : 0);
                return inlineRight + head.gap + buttons.width;
            }
            implicitHeight: {
                if (look.buttonsUnder)
                    return head.stackedBottom + head.gap + buttons.height;
                if (look.stacked)
                    return Math.max(head.stackedBottom + head.gap, buttons.height);
                return Math.max(kindIcon.height, titleText.height, head.bodyHeight, buttons.height);
            }

            // Where an inline item `itemHeight` high stands.
            function centered(itemHeight: real): real {
                return (head.implicitHeight - itemHeight) / 2;
            }

            Icon {
                id: kindIcon

                objectName: "kindIcon"
                // Beside the title when that has its own line.
                y: look.stacked ? titleText.y + (titleText.height - kindIcon.height) / 2 : head.centered(kindIcon.height)
                glyph: look.icon.glyph
                color: look.icon.color
                filled: true
            }

            TextLabel {
                id: titleText

                x: head.textX
                y: look.stacked ? head.gap : head.centered(titleText.height)
                width: Math.max(0, Math.min(look.titleNeed, look.stacked ? look.stackedRoom : look.inlineRoom - look.bodyNeed))
                text: control.title
                font.weight: Tokens.weightSemiBold
                // The toast carries the title as its name.
                Accessible.ignored: true
            }

            TextLabel {
                id: bodyText

                x: look.stacked ? head.textX : titleText.x + titleText.width + head.gap
                y: look.stacked ? titleText.y + titleText.height : head.centered(bodyText.height)
                width: Math.max(0, Math.min(bodyText.implicitWidth, Tokens.toastTextMaxWidth, look.stacked ? look.stackedRoom : look.inlineRoom - titleText.width))
                visible: control.body !== ""
                text: control.body
                color: Tokens.textSecondary
                wrapMode: Text.Wrap
                // And the body as its description.
                Accessible.ignored: true
            }

            // The buttons, in one group, so the text's room is known
            // without measuring the text.
            Row {
                id: buttons

                x: head.implicitWidth - buttons.width
                y: look.buttonsUnder ? head.stackedBottom + head.gap : head.centered(buttons.height)
                spacing: head.gap

                Repeater {
                    model: control.actions

                    Button {
                        id: actionButton

                        required property string modelData
                        required property int index

                        objectName: `action${actionButton.index}`
                        // Not anchored to the parent: a delegate the
                        // Repeater removes (the toast acted on) loses its
                        // parent before it goes.
                        y: (buttons.height - actionButton.height) / 2
                        // The first action stands out; the others recede.
                        variant: actionButton.index === 0 ? Button.Secondary : Button.Quiet
                        text: actionButton.modelData
                        onClicked: control.actionRequested(actionButton.index)
                    }
                }

                IconButton {
                    id: detailsButton

                    objectName: "detailsButton"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: control.details !== ""
                    glyph: Icons.expand_more
                    text: qsTr("Details")
                    checkable: true
                    onToggled: control.expanded = detailsButton.checked

                    // Not a plain binding, which a click would break: this one
                    // follows `expanded` set from outside too.
                    Binding {
                        detailsButton.checked: control.expanded
                    }
                }

                IconButton {
                    objectName: "closeButton"
                    anchors.verticalCenter: parent.verticalCenter
                    glyph: Icons.close
                    text: qsTr("Close")
                    onClicked: control.dismissRequested()
                }
            }
        }

        Item {
            objectName: "progressRow"
            visible: typeof control.progress === "number"
            width: head.width
            implicitHeight: progressBar.implicitHeight + Tokens.space2

            ProgressBar {
                id: progressBar

                objectName: "toastProgress"
                // Under the title, past the icon.
                x: head.textX
                width: parent.width - x - Tokens.space2
                value: typeof control.progress === "number" ? control.progress : 0
                label: control.title
            }
        }

        TextLabel {
            id: detailsText

            objectName: "detailsText"
            // Under the title, past the icon.
            leftPadding: head.textX
            bottomPadding: Tokens.space3
            width: head.width
            visible: control.expanded && control.details !== ""
            text: control.details
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
        }
    }

    background: RaisedSurface {
        implicitHeight: Tokens.toastHeight
        elevation: Tokens.elevationCard
        radius: Tokens.toastHeight / 2
    }
}
