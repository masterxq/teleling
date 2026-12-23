// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick

// Keeps a list at its beginning while rows appear or move there. A ListView otherwise stays with the row it shows
// first, so everything that arrives above it is out of sight.
Connections {
    id: root

    required property ListView view
    property bool wanted: false

    function check() {
        if (view.atYBeginning && !view.moving && !view.dragging)
            wanted = true;
    }
    function settle() {
        if (!wanted)
            return;
        wanted = false;
        if (!view.dragging)
            view.positionViewAtBeginning();
    }

    target: view.model
    function onRowsAboutToBeInserted() {
        root.check();
    }
    function onRowsInserted() {
        Qt.callLater(root.settle);
    }
    function onRowsAboutToBeMoved() {
        root.check();
    }
    function onRowsMoved() {
        Qt.callLater(root.settle);
    }
    function onModelReset() {
        root.wanted = true;
        Qt.callLater(root.settle);
    }
}
