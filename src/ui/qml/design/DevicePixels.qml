// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// The device pixel ratio, read here alone in our QML (ratioOf), and where a thin
// line has to stand so that every line of its kind looks the same: on whole
// device pixels. `ratio` is the caller's ratioOf, which need not be whole.
//
// Places count from the plot's corner, so they are on device pixels in the
// window only if that corner is: ChartView rounds its gutter with `up` for
// that, and the view itself has to stand on one.
//
// `whole` is for something else: the size of an item with a `layer`. Qt gives
// the layer's texture, and the place it is shown at, whole logical sizes, so
// the item is drawn pixel for pixel only at a size that is whole in logical
// and in device pixels.
QtObject {
    // The device pixels to a logical one in the window that `item` is in. Not
    // the screen's: Qt sizes a layer's texture by the window's, and the map
    // plugin its map; under Wayland's fractional scaling the two differ (1.5
    // and 2, say). The screen's is the best guess for an item that has no
    // window yet.
    function ratioOf(item: Item): real {
        const window = item.Window.window;
        return window ? window.devicePixelRatio : item.Screen.devicePixelRatio;
    }

    // `length` in whole device pixels: at least it (for room), or nearest to
    // it and at least one (for a line's thickness).
    function up(length: real, ratio: real): real {
        return Math.ceil(length * ratio) / ratio;
    }
    function thickness(length: real, ratio: real): real {
        return Math.max(1, Math.round(length * ratio)) / ratio;
    }

    // The left or top edge of a line of that thickness centered on `center`,
    // or as near to it as the pixels allow.
    function edge(center: real, thickness: real, ratio: real): real {
        return Math.round((center - thickness / 2) * ratio) / ratio;
    }

    // The fewest logical pixels, no fraction, that hold `length` and are whole
    // device pixels too: at 1.5 an even number, at 1.25 a multiple of 4. The
    // ratios of the systems we run on are multiples of 1/120 (Wayland's unit),
    // so one of any 120 numbers in a row does. For another ratio the length is
    // rounded up.
    function whole(length: real, ratio: real): int {
        const first = Math.ceil(length);
        for (let n = first; n < first + 120; ++n) {
            if (Math.abs(n * ratio - Math.round(n * ratio)) < 0.001)
                return n;
        }
        return first;
    }
}
