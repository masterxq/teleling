// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// When to send: day, hour and minute on wheels for the thumb, with shortcuts for the usual times.
Kirigami.Dialog {
    id: root

    // Midnight of today when the dialog opened.
    property var today: new Date()
    readonly property int days: (Teleling.limits().schedule_days || 365) - 1
    readonly property double chosenTs: new Date(today.getFullYear(), today.getMonth(), today.getDate() + dayWheel.currentIndex,
                                                hourWheel.currentIndex, minuteWheel.currentIndex).getTime()
    property double now: Date.now()
    readonly property bool possible: chosenTs > now + 30000

    signal chosen(double ts)

    // ts: the time shown first (ms), 0 for in an hour.
    function openAt(ts) {
        now = Date.now();
        today = new Date();
        show(ts > now ? new Date(ts) : new Date(now + 3600000));
        open();
    }
    function show(date) {
        const start = new Date(today.getFullYear(), today.getMonth(), today.getDate());
        const day = new Date(date.getFullYear(), date.getMonth(), date.getDate());
        // Days with a clock change are 23 or 25 hours long.
        dayWheel.currentIndex = Math.max(0, Math.min(days, Math.round((day - start) / 86400000)));
        hourWheel.currentIndex = date.getHours();
        minuteWheel.currentIndex = date.getMinutes();
    }
    function dayText(index) {
        if (index === 0)
            return i18nc("day", "Today");
        if (index === 1)
            return i18nc("day", "Tomorrow");
        const day = new Date(today.getFullYear(), today.getMonth(), today.getDate() + index);
        return Qt.locale().toString(day, i18nc("day of a scheduled message, a date format of Qt", "ddd, d MMM"));
    }

    title: i18nc("@title:dialog", "Send when?")
    preferredWidth: Kirigami.Units.gridUnit * 20
    padding: Kirigami.Units.largeSpacing
    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            objectName: "scheduleAccept"
            enabled: root.possible
            icon.name: "clock"
            text: i18nc("@action:button", "Schedule")
            onTriggered: {
                root.now = Date.now();
                if (!root.possible)
                    return;
                root.close();
                root.chosen(root.chosenTs);
            }
        }
    ]

    Timer {
        running: root.opened
        interval: 10000
        repeat: true
        onTriggered: root.now = Date.now()
    }

    component Wheel: QQC2.Tumbler {
        implicitHeight: Style.touchTarget * 4
        visibleItemCount: 5
        delegate: QQC2.Label {
            required property int index
            required property var modelData
            text: modelData
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            opacity: 1 - Math.abs(QQC2.Tumbler.displacement) / 2.6
            font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.2
            font.weight: Math.abs(QQC2.Tumbler.displacement) < 0.5 ? Font.DemiBold : Font.Normal
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        RowLayout {
            Layout.fillWidth: true
            Repeater {
                model: [{ text: i18nc("@action:button", "In an hour"), at: () => new Date(Date.now() + 3600000) },
                        { text: i18nc("@action:button", "Tomorrow morning"), at: () => new Date(root.today.getFullYear(), root.today.getMonth(), root.today.getDate() + 1, 9, 0) }]
                delegate: QQC2.Button {
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: Style.touchTarget
                    text: modelData.text
                    onClicked: root.show(modelData.at())
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Wheel {
                id: dayWheel
                objectName: "dayWheel"
                Layout.fillWidth: true
                wrap: false
                model: root.days + 1
                delegate: QQC2.Label {
                    required property int index
                    text: root.dayText(index)
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    opacity: 1 - Math.abs(QQC2.Tumbler.displacement) / 2.6
                    font.weight: Math.abs(QQC2.Tumbler.displacement) < 0.5 ? Font.DemiBold : Font.Normal
                }
            }
            Wheel {
                id: hourWheel
                objectName: "hourWheel"
                Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                model: Array.from({ length: 24 }, (v, i) => String(i).padStart(2, "0"))
            }
            QQC2.Label {
                text: ":"
                font.weight: Font.DemiBold
            }
            Wheel {
                id: minuteWheel
                objectName: "minuteWheel"
                Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                model: Array.from({ length: 60 }, (v, i) => String(i).padStart(2, "0"))
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: root.possible ? Kirigami.Theme.textColor : Kirigami.Theme.negativeTextColor
            text: root.possible ? Teleling.formatDateTime(root.chosenTs) : i18n("This time has passed.")
        }
    }
}
