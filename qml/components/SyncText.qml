// SPDX-License-Identifier: AGPL-3.0-or-later
pragma Singleton
import QtQuick
import org.teleling.models

// Texts for the connection state, shared by the chat list and the settings.
QtObject {
    // Connection and fetching: state, last and next fetch, retry after an error.
    function connection() {
        const state = ({
            online: i18nc("connection", "Connected"),
            connecting: i18nc("connection", "Connecting…"),
            draining: i18nc("connection", "Fetching messages…"),
            offline: i18nc("connection", "Offline")
        })[Teleling.connectionState] || Teleling.connectionState;
        const lines = [Teleling.connectionError ? i18nc("connection", "%1: %2", state, Teleling.connectionError) : state];
        if (Teleling.lastSync > 0)
            lines.push(i18nc("connection", "Last fetched %1", Teleling.formatDateTime(Teleling.lastSync)));
        if (Teleling.retryAt > 0)
            lines.push(i18nc("connection", "Next try %1", Teleling.formatDateTime(Teleling.retryAt)));
        else if (Teleling.nextSync > 0)
            lines.push(i18nc("connection", "Next check %1", Teleling.formatDateTime(Teleling.nextSync)));
        if (!Teleling.syncing)
            lines.push(i18nc("connection", "Tap to fetch now."));
        return lines.join("\n");
    }
}
