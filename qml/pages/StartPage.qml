// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Shown until the core runs and knows the account: while it starts, when it cannot start (wallet, database, other), and
// while the account is being logged out.
Kirigami.Page {
    id: page

    // A running core still opens its database or logs out.
    readonly property string state: Teleling.coreState === "running" ? "starting" : Teleling.coreState
    readonly property bool leaving: Teleling.coreState === "running" && Teleling.accountState === "logging_out"

    title: i18nc("@title", "Teleling")
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: Math.min(parent.width - Kirigami.Units.gridUnit * 2, Kirigami.Units.gridUnit * 24)
        icon.name: page.state === "starting" ? "" : page.state === "keyFailed" ? "dialog-password" : "dialog-error"
        type: page.state === "starting" ? Kirigami.PlaceholderMessage.Type.Informational : Kirigami.PlaceholderMessage.Type.Actionable
        text: page.leaving ? i18n("Logging out…") : page.state === "starting" ? i18n("Starting…")
            : page.state === "keyFailed" ? i18nc("@title", "Wallet not available")
            : page.state === "databaseFailed" ? i18nc("@title", "Messages cannot be opened")
            : i18nc("@title", "Teleling could not start")
        // coreError is a readable sentence; coreErrorDetail the technical rest (may be English), shown small below.
        explanation: page.state === "starting" ? ""
            : page.state === "keyFailed" ? i18n("Teleling could not get the key for your messages from the wallet. The wallet may be locked, or the request was cancelled or not answered. Your messages are not affected.\n\n%1\n\nUnlock the wallet and try again.", Teleling.coreError)
            : page.state === "databaseFailed" ? i18n("%1\n\nYou can start over. The old data is kept as a backup and is not deleted. Afterwards you log in again; your chats are on the servers of Telegram.", Teleling.coreError)
            : Teleling.coreError
        helpfulAction: Kirigami.Action {
            enabled: page.state === "keyFailed" || page.state === "startFailed"
            icon.name: "view-refresh"
            text: i18nc("@action:button", "Try Again")
            onTriggered: Teleling.retryStart()
        }

        QQC2.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: page.state === "starting"
            running: visible
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: page.state !== "starting" && text.length > 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pointSize: Style.smallPt
            color: Kirigami.Theme.disabledTextColor
            text: Teleling.coreErrorDetail
        }
        QQC2.Button {
            Layout.alignment: Qt.AlignHCenter
            visible: page.state === "databaseFailed"
            icon.name: "edit-reset"
            text: i18nc("@action:button", "Start over…")
            onClicked: resetDialog.open()
        }
    }

    Kirigami.PromptDialog {
        id: resetDialog
        title: i18nc("@title:dialog", "Start over?")
        subtitle: i18n("Teleling moves the old data aside as a backup and starts empty. You then log in again; your chats are on the servers of Telegram.")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Start over")
                icon.name: "edit-reset"
                onTriggered: {
                    resetDialog.close();
                    Teleling.requestDataReset();
                }
            }
        ]
    }
}
