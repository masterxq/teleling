// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Start a conversation: pick a contact, or find someone by phone number or username; or open a link of
// Telegram.
Kirigami.ScrollablePage {
    id: page

    readonly property string query: searchField.text.trim()
    readonly property bool looksLikePhone: /^[+0-9][0-9 ()\/-]{3,}$/.test(query)
    readonly property bool looksLikeUsername: !looksLikePhone && /^@[A-Za-z][A-Za-z0-9_]{3,31}$/.test(query)
    // A plain word may be a username as well: offered next to the matching contacts.
    readonly property bool maybeUsername: !looksLikePhone && !isLink && /^@?[A-Za-z][A-Za-z0-9_]{3,31}$/.test(query)
    readonly property bool isLink: Teleling.isTelegramLink(query)
    // Text put into the search field when the page opens.
    property string initialQuery: ""
    property bool notFound: false
    // Phone book entry being checked (number), and its name for messages.
    property string pendingNumber: ""
    property string pendingName: ""
    readonly property bool phoneBookOn: !!Teleling.settings && !!Teleling.settings.addressBookEnabled && Teleling.phoneBookActive

    title: i18nc("@title", "New chat")

    // Focus once the page is on screen: set while it is still being created and pushed, the focus ends up in a
    // scope that is not active (the keyboard opens, typing goes nowhere).
    QQC2.StackView.onActivated: searchField.forceActiveFocus()

    function lookup() {
        pendingNumber = "";
        lookupCommand.run(Teleling.lookupContact(looksLikePhone ? Teleling.toE164(Teleling.defaultCountryCode(), query) : query));
    }

    // Checks whether a phone book number is on Telegram; opens the chat if so.
    function lookupPhoneBook(number, name) {
        if (lookupCommand.busy)
            return;
        pendingNumber = number;
        pendingName = name;
        lookupCommand.run(Teleling.lookupContact(number));
    }

    PendingCommand {
        id: lookupCommand
        handlesErrors: true
        onSucceeded: data => {
            page.pendingNumber = "";
            if (data.thread)
                applicationWindow().openThread(data.thread);
            else if (data.user)
                applicationWindow().openChatWith(data.user);
        }
        onFailed: (error, text) => {
            const fromPhoneBook = page.pendingNumber.length > 0;
            page.pendingNumber = "";
            if (fromPhoneBook)
                applicationWindow().showPassiveNotification(error.startsWith("not_found") ? i18n("%1 is not on Telegram, or cannot be found by number.", page.pendingName) : text);
            else if (error.startsWith("not_found"))
                page.notFound = true;
            else
                applicationWindow().showPassiveNotification(text);
        }
    }

    header: QQC2.Control {
        padding: Kirigami.Units.largeSpacing
        contentItem: Kirigami.SearchField {
            id: searchField
            placeholderText: i18nc("@info:placeholder", "Name, phone number or username")
            inputMethodHints: Qt.ImhNoPredictiveText
            // No automatic lookups while typing: every lookup is a server request.
            autoAccept: false
            onTextChanged: page.notFound = false
            onAccepted: {
                if (page.isLink)
                    applicationWindow().openTelegramLink(page.query);
                else if (page.looksLikePhone || page.maybeUsername)
                    page.lookup();
            }
            objectName: "newChatSearch"
            Component.onCompleted: text = page.initialQuery
        }
    }

    ListView {
        id: list
        objectName: "newChatList"
        currentIndex: -1
        StayAtTop {
            view: list
        }
        model: ContactModel {
            id: contacts
            filterText: page.query
            includePhoneBook: page.phoneBookOn
        }
        section.property: "section"
        section.delegate: ColumnLayout {
            id: sectionItem
            required property string section
            readonly property bool phoneBook: section.startsWith("pb:")
            width: ListView.view.width
            spacing: 0
            // Heading above the first phone book letter.
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                visible: sectionItem.section === contacts.firstPhoneBookSection
                text: i18nc("@title:group contacts from the phone book that are not Telegram contacts", "Phone book")
                font.weight: Font.Bold
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                Layout.bottomMargin: Kirigami.Units.smallSpacing
                visible: sectionItem.section === contacts.firstPhoneBookSection
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                text: i18n("Tap a contact to check whether they use Telegram.")
            }
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                text: sectionItem.phoneBook ? sectionItem.section.substring(3) : sectionItem.section
            }
        }

        header: ColumnLayout {
            width: ListView.view.width
            spacing: 0

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                type: Kirigami.MessageType.Warning
                visible: page.notFound
                text: page.looksLikePhone ? i18n("%1 is not on Telegram, or cannot be found by number.", page.query) : i18n("No user named %1 found.", page.query)
            }

            QQC2.ItemDelegate {
                Layout.fillWidth: true
                visible: page.isLink
                implicitHeight: Style.touchTarget * 1.2
                icon.name: "insert-link"
                text: i18nc("@action", "Open this link")
                onClicked: applicationWindow().openTelegramLink(page.query)
            }
            QQC2.ItemDelegate {
                Layout.fillWidth: true
                visible: page.looksLikePhone || page.maybeUsername
                implicitHeight: Style.touchTarget * 1.2
                enabled: !lookupCommand.busy
                icon.name: page.looksLikePhone ? "phone" : "user"
                text: page.looksLikePhone ? i18nc("@action", "Message %1", Teleling.formatPhone(Teleling.toE164(Teleling.defaultCountryCode(), page.query)))
                                          : i18nc("@action", "Message @%1", page.query.replace(/^@/, ""))
                onClicked: page.lookup()
                QQC2.BusyIndicator {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    running: lookupCommand.busy && page.pendingNumber.length === 0
                    visible: running
                }
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: page.query.length === 0 && Teleling.settings && Teleling.settings.addressBookAvailable && !Teleling.settings.addressBookEnabled
                wrapMode: Text.Wrap
                font.pointSize: Style.smallPt
                color: Kirigami.Theme.disabledTextColor
                text: i18n("Tip: turn on \"Use phone book\" in the settings to see the names from it and find people by their number.")
            }
        }

        delegate: ContactDelegate {
            required property string user
            required property string avatar
            required property string number
            required property string kind
            required name
            required subtitle
            readonly property bool phoneBook: kind === "phonebook"
            avatarKey: phoneBook ? "p:" + number : user
            avatarPath: avatar
            enabled: !phoneBook || !lookupCommand.busy
            busy: phoneBook && lookupCommand.busy && page.pendingNumber === number
            onClicked: phoneBook ? page.lookupPhoneBook(number, name)
                                 : applicationWindow().openChatWith(user)
        }

        ContactsPlaceholder {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0 && !page.looksLikePhone && !page.maybeUsername && !page.isLink
            searching: page.query.length > 0
        }
    }
}
