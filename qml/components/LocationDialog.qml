// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Sending where the device is, once: looks for the position while open, shows what would be sent, and sends only on tap.
Kirigami.Dialog {
    id: root

    // Who gets it.
    property string chatTitle
    // Metres from which the position is not good for finding somebody.
    readonly property real poorAccuracy: 200
    readonly property var position: location.position
    readonly property bool found: location.state === "found" && position.lat !== undefined

    signal confirmed(var place)

    title: i18nc("@title:dialog", "Send your location?")
    preferredWidth: Kirigami.Units.gridUnit * 20
    padding: Kirigami.Units.largeSpacing
    standardButtons: Kirigami.Dialog.Cancel
    onOpened: location.active = true
    onClosed: location.active = false
    customFooterActions: [
        Kirigami.Action {
            visible: ["denied", "unavailable", "timeout"].includes(location.state)
            icon.name: "view-refresh"
            text: i18nc("@action:button", "Try Again")
            onTriggered: {
                location.active = false;
                location.active = true;
            }
        },
        Kirigami.Action {
            enabled: root.found
            icon.name: "document-send"
            text: i18nc("@action:button", "Send")
            onTriggered: {
                const place = root.position;
                root.close();
                root.confirmed(place);
            }
        }
    ]

    OwnLocation {
        id: location
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: root.found
            text: i18n("“%1” gets your present position once. It is not updated afterwards.", root.chatTitle)
        }
        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: location.state === "searching"
            running: visible
        }
        QQC2.Label {
            objectName: "locationText"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            horizontalAlignment: root.found ? Text.AlignLeft : Text.AlignHCenter
            text: {
                switch (location.state) {
                case "searching": return i18n("Looking for your position. If you are asked, allow Teleling to use it.");
                case "denied": return i18n("Teleling may not know your position. Allow it in the system settings to send it.");
                case "unavailable": return i18n("Your position is not available. The location service may be switched off or missing.");
                case "timeout": return i18n("No position was found. Outside or at a window it often works better.");
                case "found": {
                    if (!root.found)
                        return "";
                    const place = i18nc("latitude, longitude", "Coordinates: %1, %2", root.position.lat.toFixed(5), root.position.lon.toFixed(5));
                    return place + "\n" + (root.position.accuracy > 0 ? i18n("Accuracy: about %1", root.distance(root.position.accuracy)) : i18n("Accuracy: unknown"));
                }
                }
                return "";
            }
        }
        QQC2.Label {
            objectName: "locationWarning"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: root.found && (root.position.accuracy <= 0 || root.position.accuracy > root.poorAccuracy)
            color: Kirigami.Theme.neutralTextColor
            text: location.refining ? i18n("This position is very inaccurate. Wait a moment, it may get better.") : i18n("This position is very inaccurate: you may be somewhere else.")
        }
    }

    function distance(metres) {
        return metres >= 1000 ? i18nc("distance", "%1 km", Qt.locale().toString(metres / 1000, "f", 1)) : i18nc("distance", "%1 m", Math.round(metres));
    }
}
