// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models

// How messages arrive while the phone sleeps: the choice and below it what applies now.
FormCard.FormComboBoxDelegate {
    id: root

    // See PushStatus.h
    property QtObject push: Teleling.settings ? Teleling.settings.push : null
    readonly property string mode: push ? push.mode : "connection"

    function sync() {
        currentIndex = Math.max(0, indexOfValue(mode));
    }
    // What happens without pushes. How often is up to the system when always connected.
    function ownWay() {
        const s = Teleling.settings;
        if (!s || s.syncMode !== "economical")
            return i18n("Teleling wakes the phone briefly at short intervals and looks for messages itself.");
        return s.wakeupInterval > 0 ? i18np("Teleling looks for messages itself every minute.", "Teleling looks for messages itself every %1 minutes.", s.wakeupInterval)
                                    : i18n("Messages arrive when you use the phone again.");
    }
    readonly property string statusText: status()
    function status() {
        if (!push)
            return "";
        if (!push.available)
            return i18n("There is no push service on this phone.") + " " + ownWay();
        if (mode === "connection")
            return ownWay();
        switch (push.state) {
        case "active":
            return push.lastPush > 0 ? i18n("A push service wakes Teleling for new messages, last on %1.", Teleling.formatDateTime(push.lastPush))
                                     : i18n("A push service wakes Teleling for new messages. It has not had to yet.");
        case "connecting":
            return i18n("The push service is not ready yet.") + " " + ownWay();
        case "fallback":
            return (push.fallbackUntil > 0 ? i18n("The push service missed messages and is paused until %1.", Teleling.formatDateTime(push.fallbackUntil))
                                           : i18n("The push service missed messages and is paused.")) + " " + ownWay();
        case "rejected":
            return i18n("Telegram does not accept the push service at the moment.") + " " + ownWay();
        }
        return ownWay();
    }

    visible: !!push
    enabled: !!push && push.available
    text: i18nc("@label:listbox", "Messages while asleep")
    // Greyed out it would be hard to read: then the page shows the text below.
    description: enabled ? statusText : ""
    textRole: "text"
    valueRole: "value"
    model: [
        { text: i18nc("messages while asleep", "Automatic"), value: "auto" },
        { text: i18nc("messages while asleep", "Push"), value: "push" },
        { text: i18nc("messages while asleep", "Own connection"), value: "connection" }
    ]
    onModeChanged: sync()
    Component.onCompleted: sync()
    onActivated: push.mode = currentValue
}
