// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import org.teleling.models
import org.teleling.ui

// Fills the text of an ad and tells once per ad that all of it was on screen: inside view, in an active window that shows
// the page. A text higher than the view counts when its beginning and its end were there.
Item {
    id: root

    // Id of the ad
    property string ad
    // The part of the window the text is seen through
    property Item view
    // Whether it can be on screen at all; it is looked for only then.
    property bool shown: false

    signal seen()

    property bool done: false
    property bool topSeen: false
    property bool bottomSeen: false
    onAdChanged: done = topSeen = bottomSeen = false

    readonly property var win: applicationWindow()

    anchors.fill: parent

    Timer {
        interval: 250
        repeat: true
        running: root.shown && !root.done && root.ad.length > 0 && Teleling.windowActive
        onTriggered: {
            if (!root.visible || root.height <= 0 || !root.view || root.win.pageStack.layers.depth > 1 || root.win.pageStack.columnView.moving
                || root.view.moving === true)
                return;
            const top = root.mapToItem(root.view, 0, 0).y;
            const bottom = top + root.height;
            const above = top >= -1 && top < root.view.height;
            const below = bottom <= root.view.height + 1 && bottom > 0;
            if (root.height > root.view.height) {
                root.topSeen = root.topSeen || above;
                root.bottomSeen = root.bottomSeen || below;
            } else {
                root.topSeen = root.bottomSeen = above && below;
            }
            if (root.topSeen && root.bottomSeen) {
                root.done = true;
                root.seen();
            }
        }
    }
}
