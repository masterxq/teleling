// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.prison.scanner
import QtMultimedia
import org.teleling.models
import org.teleling.ui

// Logging in another device: the camera reads the code it shows, the user agrees, Telegram logs it in. Codes come from
// the camera only, never from a link or the clipboard.
Kirigami.Page {
    id: page

    property string problem
    // Code read and waiting for an answer; nothing more is read meanwhile.
    property string code
    // Linked session, once it worked.
    property var linked: null
    readonly property bool scanning: Teleling.windowActive && page.isCurrentPage && page.visible && code.length === 0 && linked === null
                                     && !linkCommand.busy && problem.length === 0

    title: i18nc("@title", "Link a device")

    function read(text) {
        if (!scanning || !text)
            return;
        if (Teleling.isLoginLink(text)) {
            code = text;
            linkDialog.open();
        } else {
            problem = i18n("This is not a login code of Telegram.");
        }
    }

    CodeCamera {
        id: camera
        videoSink: output.videoSink
        active: page.scanning
    }
    // A reader tells about a code only once: a new one for every try. It goes away with "scanning", so not from inside
    // its own signal.
    Instantiator {
        active: page.scanning
        delegate: VideoScanner {
            formats: Format.QRCode
            videoSink: output.videoSink
            onResultContentChanged: result => Qt.callLater(page.read, result.hasText ? result.text : "")
        }
    }
    PendingCommand {
        id: linkCommand
        handlesErrors: true
        onSucceeded: data => page.linked = data.session || ({})
        onFailed: (error, text) => page.problem = text.charAt(0).toUpperCase() + text.slice(1) + "."
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Kirigami.Units.largeSpacing

        QQC2.Label {
            Layout.fillWidth: true
            visible: page.linked === null
            wrapMode: Text.Wrap
            text: i18n("Open Telegram on the other device, choose to log in with a QR code, and point the camera at it.")
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.linked === null
            radius: Kirigami.Units.largeSpacing
            color: "black"
            clip: true
            VideoOutput {
                id: output
                anchors.fill: parent
                fillMode: VideoOutput.PreserveAspectCrop
                visible: camera.state === "running"
                transform: Scale {
                    origin.x: output.width / 2
                    xScale: camera.front ? -1 : 1
                }
            }
            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 2
                visible: camera.state !== "running"
                spacing: Kirigami.Units.largeSpacing
                QQC2.BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: camera.state === "starting" || linkCommand.busy
                    running: visible
                }
                QQC2.Label {
                    objectName: "cameraText"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: "white"
                    text: linkCommand.busy ? i18n("Logging in the other device…")
                        : page.problem ? page.problem
                        : camera.state === "starting" ? i18n("Starting the camera. If you are asked, allow Teleling to use it.")
                        : camera.state === "denied" ? i18n("Teleling may not use the camera. Allow it in the system settings to read the code.")
                        : camera.state === "timeout" ? i18n("The camera does not respond. Close other apps that use it and try again.")
                        : camera.state === "unavailable" ? i18n("No camera can be used here. Log in on the other device with your phone number instead; the code arrives here as a message.")
                        : ""
                }
                QQC2.Button {
                    objectName: "scanAgain"
                    Layout.alignment: Qt.AlignHCenter
                    implicitHeight: Style.touchTarget
                    visible: !linkCommand.busy && (page.problem.length > 0 || camera.state === "denied" || camera.state === "timeout" || camera.state === "unavailable")
                    icon.name: "view-refresh"
                    text: page.problem ? i18nc("@action:button", "Scan again") : i18nc("@action:button", "Try Again")
                    onClicked: {
                        if (page.problem)
                            page.problem = "";
                        else
                            camera.retry();
                    }
                }
            }
            QQC2.Button {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.largeSpacing
                visible: camera.state === "running" && camera.canSwitch
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                icon.name: "exchange-positions-clockwise-symbolic"
                display: QQC2.AbstractButton.IconOnly
                text: i18nc("@action:button", "Other camera")
                onClicked: camera.switchCamera()
            }
        }

        Kirigami.PlaceholderMessage {
            objectName: "linkedMessage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.linked !== null
            icon.name: "dialog-ok"
            text: i18n("The device is logged in")
            explanation: page.linked ? [page.linked.app, page.linked.device, page.linked.location].filter(t => t).join("\n") : ""
        }
    }

    Kirigami.PromptDialog {
        id: linkDialog
        objectName: "linkDialog"
        property bool agreed: false
        title: i18nc("@title:dialog", "Log in this device?")
        subtitle: i18n("The device that shows the code gets full access to your account. Go on only if it is your own device and you started the login there yourself. Never scan a code somebody sent you.")
        standardButtons: Kirigami.Dialog.Cancel
        onOpened: agreed = false
        onClosed: {
            const url = page.code;
            page.code = "";
            if (agreed)
                linkCommand.run(Teleling.linkDevice(url));
            else
                page.problem = i18n("Nothing was logged in.");
        }
        customFooterActions: [
            Kirigami.Action {
                icon.name: "dialog-ok"
                text: i18nc("@action:button", "Log in the device")
                onTriggered: {
                    linkDialog.agreed = true;
                    linkDialog.close();
                }
            }
        ]
    }
}
