// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// A phone number: country code and the number as dialled there.
RowLayout {
    id: root

    property alias text: numberField.text
    property alias field: numberField
    readonly property bool complete: text.replace(/\D/g, "").length > 3
    readonly property string e164: Teleling.toE164(countryBox.currentValue, text)

    signal accepted()

    Layout.fillWidth: true

    QQC2.ComboBox {
        id: countryBox
        Layout.preferredWidth: Kirigami.Units.gridUnit * 5.5
        implicitHeight: Style.touchTarget
        popup.width: Math.max(width, Math.min(root.width, Kirigami.Units.gridUnit * 18))
        model: Teleling.countryCodes()
        textRole: "name"
        valueRole: "code"
        displayText: currentValue
        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(Teleling.defaultCountryCode()))
        delegate: QQC2.ItemDelegate {
            required property var modelData
            required property int index
            width: ListView.view ? ListView.view.width : implicitWidth
            text: modelData.name + "  " + modelData.code
            highlighted: countryBox.highlightedIndex === index
        }
    }
    TouchField {
        id: numberField
        objectName: "loginNumber"
        placeholderText: i18nc("@info:placeholder", "Phone number")
        inputMethodHints: Qt.ImhDialableCharactersOnly
        onAccepted: root.accepted()
    }
}
