// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// How the Details card grows and shrinks to what its content asks for
// (docs/chart-design.md §7.1, decision 144): the content is laid out at once,
// and the card's lower edge follows. With it goes what stands under the chart's
// plots, the time axis and the footer.
//
// It holds how far each of the two still is from its place, in whole pixels:
// above 0 while it is to move down. A change on the way adds to that, so the
// next motion begins where this one is.
QtObject {
    id: growth

    // The height that the content asks for, and the plots' part of it: 0
    // without a chart.
    required property real cardHeight
    required property real plotsHeight
    // The card is on the screen. What changes before is there at once.
    required property bool steady

    readonly property int cardLag: Math.round(own.card)
    readonly property int plotsLag: Math.round(own.plots)

    onCardHeightChanged: {
        const by = growth.cardHeight - own.cardBefore;
        own.cardBefore = growth.cardHeight;
        own.lag(by, 0);
    }
    onPlotsHeightChanged: {
        const by = growth.plotsHeight - own.plotsBefore;
        own.plotsBefore = growth.plotsHeight;
        own.lag(0, by);
    }
    onSteadyChanged: {
        if (!growth.steady)
            own.arrive();
    }

    readonly property QtObject state: QtObject {
        id: own

        property real card: 0
        property real plots: 0
        property real cardBefore: 0
        property real plotsBefore: 0

        function arrive() {
            motion.stop();
            own.card = 0;
            own.plots = 0;
        }

        function lag(card: real, plots: real) {
            if (!growth.steady || !Tokens.motion) {
                own.arrive();
                return;
            }
            motion.stop();
            own.card += card;
            own.plots += plots;
            motion.duration = own.card + own.plots >= 0 ? Tokens.durationLong : Tokens.durationMedium;
            motion.start();
        }
    }

    readonly property ParallelAnimation motion: ParallelAnimation {
        id: motion

        property int duration: 0

        NumberAnimation {
            target: own
            property: "card"
            to: 0
            duration: motion.duration
            easing.type: Tokens.easing
        }
        NumberAnimation {
            target: own
            property: "plots"
            to: 0
            duration: motion.duration
            easing.type: Tokens.easing
        }
    }
}
