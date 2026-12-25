// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.ui

// Buttons of a bot in the rows it sent, the ones of a row equally wide: below a message, or as its keyboard.
ColumnLayout {
    id: root

    // [[{text, style, …}]]
    property var rows: []
    // Only a real change builds them anew: a press must not be lost because the chat was updated meanwhile.
    property var shownRows: []
    onRowsChanged: if (JSON.stringify(rows) !== JSON.stringify(shownRows)) shownRows = rows
    // Whether the button at this place waits for its answer: it shows that and takes no further tap.
    property var isBusy: (row, column) => false
    // Width at which no text is cut.
    readonly property real wantedWidth: {
        let most = 0;
        for (const row of shownRows) {
            const widest = Math.max(...row.map(b => metrics.advanceWidth(b.text || "")), 0);
            most = Math.max(most, row.length * (Math.ceil(widest) + 2 * pad + 2) + (row.length - 1) * spacing);
        }
        return most;
    }
    readonly property real pad: Kirigami.Units.largeSpacing

    signal pressed(int row, int column, var button)
    signal held()

    spacing: Kirigami.Units.smallSpacing

    FontMetrics {
        id: metrics
        font: Kirigami.Theme.defaultFont
    }

    Repeater {
        model: root.shownRows
        delegate: RowLayout {
            id: line
            required property var modelData
            required property int index
            Layout.fillWidth: true
            spacing: root.spacing
            Repeater {
                model: line.modelData
                delegate: QQC2.AbstractButton {
                    id: button
                    objectName: "botButton"
                    required property var modelData
                    required property int index
                    readonly property bool busy: root.isBusy(line.index, index)
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    // Equal shares, whatever the texts want.
                    Layout.preferredWidth: 1
                    implicitHeight: Math.max(Style.touchTarget, label.implicitHeight + topPadding + bottomPadding)
                    // Many in a row need the room for their text.
                    horizontalPadding: line.modelData.length > 3 ? 2 : Kirigami.Units.smallSpacing
                    verticalPadding: Kirigami.Units.smallSpacing
                    // A tap leaves the focus where it is: the on-screen keyboard would move the button away.
                    focusPolicy: Qt.TabFocus
                    text: modelData.text || ""
                    Accessible.name: text
                    // Enabled while busy: a disabled one would hand the tap on to the message below it.
                    onClicked: if (!busy) root.pressed(line.index, index, modelData)
                    onPressAndHold: root.held()
                    background: Rectangle {
                        radius: Kirigami.Units.smallSpacing * 2
                        color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, button.pressed ? 0.2 : 0.11)
                        border.width: button.visualFocus ? 2 : 0
                        border.color: Style.accentText
                    }
                    contentItem: QQC2.Label {
                        id: label
                        text: button.text
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        opacity: button.busy ? 0.3 : 1
                        color: ({ primary: Style.accentText, success: Kirigami.Theme.positiveTextColor, danger: Kirigami.Theme.negativeTextColor })[button.modelData.style]
                               || Kirigami.Theme.textColor
                    }
                    QQC2.BusyIndicator {
                        objectName: "botButtonBusy"
                        anchors.centerIn: parent
                        width: Kirigami.Units.iconSizes.medium
                        height: width
                        visible: running
                        running: button.busy
                    }
                }
            }
        }
    }
}
