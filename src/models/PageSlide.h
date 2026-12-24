// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickItem>

class QPropertyAnimation;
class QQuickWindow;

// Touches and clicks while the pages of Kirigami's row slide. Its ColumnView takes a touch during the slide for the start
// of a swipe, stops there and snaps to the leftmost page it still sees: a tap in a chat that has just been opened goes
// back to the list, also when only a fraction of a pixel is missing (the slide ends slowly), and closes the chat.
//
// Here the slide jumps to its end first when it is nearly there, and the touch is delivered as usual. Earlier the page
// under the finger is not the one the user sees coming: that touch is dropped as a whole.
class PageSlide : public QObject
{
    Q_OBJECT
    // pageStack.columnView
    Q_PROPERTY(QQuickItem *columnView READ columnView WRITE setColumnView NOTIFY columnViewChanged)

public:
    using QObject::QObject;

    QQuickItem *columnView() const { return m_view; }
    void setColumnView(QQuickItem *view);

Q_SIGNALS:
    void columnViewChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void watch(QQuickWindow *window);
    // The slide, if one is running.
    QPropertyAnimation *slide() const;
    // True when a press now is to be dropped.
    bool pressed();

    QPointer<QQuickItem> m_view;
    QPointer<QQuickWindow> m_window;
    bool m_dropping = false;
};
