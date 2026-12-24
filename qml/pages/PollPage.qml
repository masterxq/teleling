// SPDX-License-Identifier: AGPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.teleling.models
import org.teleling.ui

// Making a poll or a quiz for a chat. A long press on Send offers to send it silently or later.
FormPage {
    id: page

    property string threadId
    // Channels have only anonymous polls.
    property bool anonymousOnly: false
    property bool canWhenOnline: false

    readonly property var limits: Teleling.limits()
    readonly property int maxOptions: limits.poll_options || 10
    readonly property var filled: {
        count; // re-evaluate when a text changes
        const list = [];
        for (let i = 0; i < options.count; ++i) {
            if (options.get(i).text.trim().length > 0)
                list.push(i);
        }
        return list;
    }
    property int count: 0
    // Row of the right answer of a quiz.
    property int correct: -1
    readonly property bool complete: questionField.text.trim().length > 0 && filled.length >= 2 && (!quizBox.checked || filled.includes(correct))

    signal sent()

    title: i18nc("@title", "New poll")
    firstField: questionField

    ListModel {
        id: options
        Component.onCompleted: {
            append({ text: "" });
            append({ text: "" });
        }
    }
    function setOption(row, text) {
        options.setProperty(row, "text", text);
        // There is always an empty one to go on with.
        if (options.get(options.count - 1).text.length > 0 && options.count < maxOptions)
            options.append({ text: "" });
        ++count;
    }
    function send(how) {
        if (!complete || busy)
            return;
        const poll = { question: questionField.text.trim(), options: filled.map(i => options.get(i).text.trim()), anonymous: anonymousOnly || anonymousBox.checked,
                       multiple: multipleBox.checked && !quizBox.checked, quiz: quizBox.checked };
        if (quizBox.checked) {
            poll.correct = [filled.indexOf(correct)];
            poll.explanation = explanationField.text.trim();
        }
        runId(() => Teleling.send(Object.assign({ thread: threadId, poll: poll }, how || {})), () => {
            sendMenu.confirm(how || {});
            page.sent();
            page.close();
        });
    }

    TouchField {
        id: questionField
        objectName: "pollQuestion"
        placeholderText: i18nc("@info:placeholder", "Question")
        maximumLength: page.limits.poll_question || 255
        onAccepted: nextItemInFocusChain().forceActiveFocus()
    }
    Repeater {
        model: options
        delegate: RowLayout {
            id: row
            required property int index
            Layout.fillWidth: true
            QQC2.RadioButton {
                objectName: "pollCorrect"
                visible: quizBox.checked
                implicitWidth: Style.touchTarget
                implicitHeight: Style.touchTarget
                checked: page.correct === row.index
                autoExclusive: false
                Accessible.name: i18n("Right answer")
                onClicked: {
                    page.correct = row.index;
                    checked = Qt.binding(() => page.correct === row.index);
                }
            }
            TouchField {
                objectName: "pollOption"
                placeholderText: i18nc("@info:placeholder", "Answer %1", row.index + 1)
                maximumLength: page.limits.poll_option || 100
                onTextChanged: page.setOption(row.index, text)
                onAccepted: nextItemInFocusChain().forceActiveFocus()
            }
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: quizBox.checked
        wrapMode: Text.Wrap
        font.pointSize: Style.smallPt
        color: Kirigami.Theme.disabledTextColor
        text: i18n("Mark the right answer.")
    }
    TouchField {
        id: explanationField
        visible: quizBox.checked
        placeholderText: i18nc("@info:placeholder", "Explanation, shown after answering (optional)")
        maximumLength: page.limits.poll_explanation || 200
    }
    TouchCheckBox {
        id: anonymousBox
        objectName: "pollAnonymous"
        visible: !page.anonymousOnly
        checked: true
        text: i18nc("@option:check", "Anonymous: nobody sees who voted for what")
    }
    TouchCheckBox {
        id: multipleBox
        objectName: "pollMultiple"
        enabled: !quizBox.checked
        text: i18nc("@option:check", "Several answers allowed")
    }
    TouchCheckBox {
        id: quizBox
        objectName: "pollQuiz"
        text: i18nc("@option:check", "Quiz: one answer is right")
    }
    MainButton {
        objectName: "formSubmit"
        enabled: page.complete && !page.busy
        icon.name: "document-send"
        text: i18nc("@action:button", "Send")
        onClicked: page.send({})
        onPressAndHold: sendMenu.open()
    }
    SendMenu {
        id: sendMenu
        canWhenOnline: page.canWhenOnline
        onChosen: options => page.send(options)
    }
}
