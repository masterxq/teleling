// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// What can be done with sponsored messages (ad) and sponsored chats in the search (search_ad): open, tell who pays for
// it, report. Shows nothing by itself but its menu and dialogs.
Item {
    id: root

    // The chat with the ads, empty in the search.
    property string threadId
    // The ad of the open menu or dialog.
    property var current: ({})
    readonly property var win: applicationWindow()

    // This ad is shown no longer; no id: none at all.
    signal gone(string id)
    Connections {
        target: root.win
        function onAdsHidden() {
            root.gone("");
        }
    }

    function fields(ad, more) {
        return Object.assign(threadId ? { id: ad.id, thread: threadId } : { id: ad.id }, more || {});
    }
    // For Telegram's count: nothing the user has to know about.
    function tell(cmd, fields) {
        Teleling.claim(Teleling.request(cmd, fields));
    }
    function viewed(ad) {
        tell("ad_viewed", fields(ad));
    }

    function open(ad, media) {
        tell("ad_clicked", fields(ad, { media: !!media }));
        if (ad.trusted) {
            win.openTelegramLink(ad.url);
        } else {
            current = ad;
            linkDialog.open();
        }
    }
    // A video with sound plays, everything else leads to where the ad does.
    function openMedia(ad) {
        if (ad.media.kind !== "video") {
            open(ad, true);
            return;
        }
        tell("ad_clicked", fields(ad, { media: true }));
        win.openLayer("pages/ImageViewerPage.qml", { source: ad.media.file, kind: "video", canSave: false });
    }

    function hasInfo(ad) {
        return !!(ad.sponsor_info || ad.additional_info);
    }
    // Sponsored chats in the search can always be reported.
    function canReport(ad) {
        return !!ad.can_report || !threadId;
    }
    function hasMenu(ad) {
        return !!ad && (hasInfo(ad) || canReport(ad));
    }
    function openMenu(ad) {
        if (!hasMenu(ad))
            return;
        current = ad;
        menu.open();
    }
    function closePopups() {
        reportCommand.commandId = -1;
        menu.close();
        infoDialog.close();
        linkDialog.close();
        reportDialog.close();
    }

    LazyPopup {
        id: menu
        objectName: "adMenu"
        sourceComponent: ActionSheet {
            actions: [
                Kirigami.Action {
                    icon.name: "documentinfo"
                    text: i18nc("@action who pays for an advertisement", "Sponsor info")
                    visible: root.hasInfo(root.current)
                    onTriggered: infoDialog.open()
                },
                Kirigami.Action {
                    icon.name: "dialog-warning"
                    text: i18nc("@action", "Report ad")
                    visible: root.canReport(root.current)
                    onTriggered: root.report("")
                }
            ]
        }
    }

    // Texts and addresses of others: never as markup.
    component PlainText: QQC2.Label {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        visible: text.length > 0
    }

    LazyPopup {
        id: infoDialog
        objectName: "adInfoDialog"
        sourceComponent: Kirigami.Dialog {
            title: i18nc("@title:dialog who pays for an advertisement", "Sponsor info")
            standardButtons: Kirigami.Dialog.Close
            preferredWidth: Kirigami.Units.gridUnit * 20
            padding: Kirigami.Units.largeSpacing
            ColumnLayout {
                spacing: Kirigami.Units.largeSpacing
                PlainText {
                    objectName: "adSponsorInfo"
                    text: root.current.sponsor_info || ""
                }
                PlainText {
                    text: root.current.additional_info || ""
                }
            }
        }
    }

    LazyPopup {
        id: linkDialog
        objectName: "adLinkDialog"
        sourceComponent: Kirigami.Dialog {
            id: dialog
            title: i18nc("@title:dialog", "Open this address?")
            standardButtons: Kirigami.Dialog.Cancel
            preferredWidth: Kirigami.Units.gridUnit * 20
            padding: Kirigami.Units.largeSpacing
            ColumnLayout {
                spacing: Kirigami.Units.largeSpacing
                PlainText {
                    objectName: "adAddress"
                    text: root.current.url || ""
                    wrapMode: Text.WrapAnywhere
                }
            }
            customFooterActions: [
                Kirigami.Action {
                    text: i18nc("@action:button an address", "Open")
                    icon.name: "internet-services"
                    onTriggered: {
                        dialog.close();
                        const url = root.current.url || "";
                        if (/^https?:/i.test(url))
                            Teleling.openExternally(url);
                        else
                            root.win.openTelegramLink(url);
                    }
                }
            ]
        }
    }

    // ---- reporting: Telegram asks what is wrong, sometimes in several steps
    property var question: ({})
    function report(option) {
        reportCommand.ad = current;
        reportCommand.run(Teleling.request("ad_report", fields(current, option ? { option: option } : {})));
    }
    PendingCommand {
        id: reportCommand
        property var ad
        onSucceeded: data => {
            if (data.state === "choose") {
                root.question = data;
                reportDialog.open();
                return;
            }
            reportDialog.close();
            switch (data.state) {
            case "reported":
                root.win.showConfirmation(i18n("Thank you, the ad was reported."));
                break;
            case "hidden":
                root.win.showConfirmation(i18n("Ads are hidden from now on."));
                root.win.adsHidden();
                return;
            case "premium_required":
                root.win.showPassiveNotification(i18n("Only subscribers of Telegram Premium can hide ads."), "long");
                return;
            case "expired":
                root.win.showConfirmation(i18n("This ad is no longer shown."));
                break;
            default:
                return;
            }
            root.gone(ad.id);
        }
        onFailed: reportDialog.close()
    }
    LazyPopup {
        id: reportDialog
        objectName: "adReportDialog"
        sourceComponent: Kirigami.Dialog {
            title: root.question.title || i18nc("@title:dialog", "Report ad")
            standardButtons: Kirigami.Dialog.Cancel
            preferredWidth: Kirigami.Units.gridUnit * 20
            onClosed: reportCommand.commandId = -1
            ColumnLayout {
                spacing: 0
                enabled: !reportCommand.busy
                Repeater {
                    model: root.question.options || []
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        objectName: "adReportOption"
                        Layout.fillWidth: true
                        implicitHeight: Math.max(Style.touchTarget, implicitContentHeight + topPadding + bottomPadding)
                        text: modelData.text
                        contentItem: PlainText {
                            text: modelData.text
                            verticalAlignment: Text.AlignVCenter
                        }
                        onClicked: root.report(modelData.id)
                    }
                }
            }
        }
    }
}
