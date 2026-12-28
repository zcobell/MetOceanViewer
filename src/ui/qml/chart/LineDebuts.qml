// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The lines of data that a fetch has just brought draw in from left to right
// (docs/chart-design.md §7.1, decision 144). Every line is laid out whole, and
// its LineLayer shows it up to shareOf() of the plot. Each debut runs by itself:
// a compared station that lands meanwhile leaves the ones under way alone.
QtObject {
    id: debuts

    required property Chart chart

    // The share of the plot's width, from the left, that shows the lines of
    // `debut` (Chart.unseenDebuts; 0 for a line that is there at once): nothing
    // of them until begin().
    function shareOf(debut: int): real {
        if (debut === 0 || !Tokens.motion)
            return 1;
        const run = own.runs[debut];
        if (run)
            return run.share;
        return debuts.chart.unseenDebuts.includes(debut) ? 0 : 1;
    }

    // The chart shows: every debut not seen yet begins.
    function begin() {
        const unseen = debuts.chart.unseenDebuts;
        if (unseen.length === 0)
            return;
        if (Tokens.motion) {
            const runs = Object.assign({}, own.runs);
            for (const debut of unseen)
                runs[debut] = one.createObject(debuts, {
                    debut: debut
                });
            own.runs = runs;
        }
        debuts.chart.seeDebuts();
    }

    readonly property QtObject state: QtObject {
        id: own

        // The Runs under way, by their debut. Replaced, never changed.
        property var runs: ({})
    }

    readonly property Component one: Component {
        id: one

        QtObject {
            id: run

            required property int debut
            property real share: 0

            readonly property NumberAnimation reveal: NumberAnimation {
                target: run
                property: "share"
                to: 1
                duration: Tokens.durationDraw
                easing.type: Tokens.easingDraw
                running: true
                onFinished: {
                    const runs = Object.assign({}, own.runs);
                    delete runs[run.debut];
                    own.runs = runs;
                    run.destroy();
                }
            }
        }
    }
}
