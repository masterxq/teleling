// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import org.kde.kirigami as Kirigami

// Empty contact list: nothing found, or no contacts in the account.
Kirigami.PlaceholderMessage {
    property bool searching: false

    icon.name: searching ? "search" : "im-user"
    text: searching ? i18n("No matching contacts") : i18n("No contacts yet")
    explanation: searching ? i18n("Enter a phone number with country code or a username like @name to find someone new.")
                           : i18n("The contacts of your Telegram account appear here. Enter a phone number or a username above to find someone.")
}
