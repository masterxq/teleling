// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PageSlide.h"

#include <QEvent>
#include <QPropertyAnimation>
#include <QQuickWindow>

#include <cmath>
#include <utility>

namespace
{
// So far (logical pixels) the finger still meets what it was aimed at.
constexpr qreal Near = 12;
}

void PageSlide::setColumnView(QQuickItem *view)
{
    if (view == m_view)
        return;
    if (m_view)
        m_view->disconnect(this);
    m_view = view;
    if (m_view)
        connect(m_view, &QQuickItem::windowChanged, this, &PageSlide::watch);
    watch(m_view ? m_view->window() : nullptr);
    Q_EMIT columnViewChanged();
}

void PageSlide::watch(QQuickWindow *window)
{
    if (window == m_window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    m_dropping = false;
    if (m_window)
        m_window->installEventFilter(this);
}

QPropertyAnimation *PageSlide::slide() const
{
    // Otherwise it does not filter touches.
    if (!m_view || !m_view->isVisible() || !m_view->property("interactive").toBool())
        return nullptr;
    const auto children = m_view->childItems();
    for (QQuickItem *child : children) {
        auto *animation = child->findChild<QPropertyAnimation *>(QString(), Qt::FindDirectChildrenOnly);
        if (animation && animation->targetObject() == child && animation->propertyName() == "x"
            && animation->state() == QAbstractAnimation::Running)
            return animation;
    }
    return nullptr;
}

bool PageSlide::pressed()
{
    QPropertyAnimation *animation = slide();
    if (!animation)
        return false;
    if (std::abs(animation->endValue().toReal() - animation->currentValue().toReal()) > Near)
        return true;
    // To the end, not stop(): that leaves the pages where they are.
    animation->setCurrentTime(animation->totalDuration());
    return false;
}

bool PageSlide::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::MouseButtonPress:
        m_dropping = pressed();
        return m_dropping;
    case QEvent::TouchUpdate:
    case QEvent::MouseMove:
    case QEvent::MouseButtonDblClick:
        return m_dropping;
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
    case QEvent::MouseButtonRelease:
        return std::exchange(m_dropping, false);
    default:
        return false;
    }
}
