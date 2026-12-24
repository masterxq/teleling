// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.teleling.models
import org.teleling.ui

// How long without use before something happens: choices in days, plus the current value when it is another one.
FormCard.FormComboBoxDelegate {
    id: root

    property int days: 0
    property var choices: []

    signal chosen(int days)

    function name(d) {
        if (d % 365 === 0)
            return i18np("1 year", "%1 years", d / 365);
        if (d >= 60)
            return i18np("1 month", "%1 months", Math.round(d / 30.4));
        return d % 7 === 0 && d < 28 ? i18np("1 week", "%1 weeks", d / 7) : i18np("1 day", "%1 days", d);
    }
    function sync() {
        currentIndex = indexOfValue(days);
    }

    textRole: "text"
    valueRole: "value"
    model: (choices.includes(days) || days <= 0 ? choices : choices.concat([days]).sort((a, b) => a - b)).map(d => ({ text: name(d), value: d }))
    onModelChanged: Qt.callLater(sync)
    onDaysChanged: Qt.callLater(sync)
    Component.onCompleted: sync()
    onActivated: if (currentValue !== days) root.chosen(currentValue)
}
