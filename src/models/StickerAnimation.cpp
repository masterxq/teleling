// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StickerAnimation.h"
#include "StickerFile.h"

#include <QCoreApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QThreadPool>

namespace
{
constexpr int Interval = 33; // 30 pictures a second are enough
constexpr int MaxPixels = 512;

QThreadPool *pool()
{
    static QThreadPool *p = [] {
        auto *p = new QThreadPool(QCoreApplication::instance());
        p->setMaxThreadCount(2);
        p->setThreadPriority(QThread::LowPriority);
        return p;
    }();
    return p;
}
}

struct StickerAnimation::Job {
    QString path, format;
    std::shared_ptr<StickerFile> file;
    qint64 at = 0; // ms played, over all runs
    int loops = 0;
    int size = 0;
    // Result
    qint64 last = -1;
    QImage image;
    bool end = false;

    void run()
    {
        if (!file)
            file = StickerFile::open(path, format);
        if (!file)
            return;
        const qint64 length = qMax(qint64(1), file->duration());
        end = at >= length * loops;
        image = file->picture(end ? 0 : at % length, size, last);
    }
};

StickerAnimation::StickerAnimation(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &StickerAnimation::step);
}

StickerAnimation::~StickerAnimation()
{
    release();
}

// Ends the use of the file; closing it may take a moment.
void StickerAnimation::release()
{
    m_timer.stop();
    m_job.reset();
    m_clock.invalidate();
    m_played = 0;
    m_last = -1;
    if (m_open && !QCoreApplication::closingDown())
        pool()->start([file = std::move(m_open)]() mutable { file.reset(); });
    m_open.reset();
}

void StickerAnimation::setFile(const QString &file)
{
    if (file == m_file)
        return;
    m_file = file;
    release();
    setFinished(false);
    if (m_failed) {
        m_failed = false;
        Q_EMIT failedChanged();
    }
    if (!m_image.isNull()) {
        m_image = {};
        update();
        Q_EMIT drawnChanged();
    }
    Q_EMIT fileChanged();
    schedule();
}

void StickerAnimation::setRunning(bool running)
{
    if (running == m_running)
        return;
    m_running = running;
    if (!running) {
        m_timer.stop();
        if (m_clock.isValid())
            m_played += m_clock.elapsed();
        m_clock.invalidate();
    }
    Q_EMIT runningChanged();
    schedule();
}

void StickerAnimation::play()
{
    if (!m_finished)
        return;
    setFinished(false);
    schedule();
}

void StickerAnimation::setFinished(bool finished)
{
    if (finished == m_finished)
        return;
    m_finished = finished;
    Q_EMIT finishedChanged();
}

void StickerAnimation::schedule()
{
    if (m_running && !m_finished && !m_failed && !m_file.isEmpty() && !m_job && !m_timer.isActive() && width() >= 1 && height() >= 1)
        m_timer.start(m_clock.isValid() ? Interval : 0);
}

void StickerAnimation::step()
{
    if (!m_clock.isValid())
        m_clock.start();
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    auto job = std::make_shared<Job>();
    job->path = m_file;
    job->format = m_format;
    job->file = m_open;
    // Opening takes a moment: it always begins with the first picture.
    job->at = m_open ? m_played + m_clock.elapsed() : 0;
    job->loops = m_loops;
    job->size = qBound(1, qRound(qMin(width(), height()) * ratio), MaxPixels);
    job->last = m_last;
    m_job = job;
    pool()->start([self = QPointer<StickerAnimation>(this), job] {
        job->run();
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, job] {
                if (self && self->m_job == job)
                    self->show(job);
            },
            Qt::QueuedConnection);
    });
}

void StickerAnimation::show(const std::shared_ptr<Job> &job)
{
    m_job.reset();
    if (!job->file || job->last < 0) {
        m_open = job->file;
        release();
        m_image = {};
        update();
        m_failed = true;
        Q_EMIT failedChanged();
        Q_EMIT drawnChanged();
        return;
    }
    if (!m_open) {
        m_open = job->file;
        m_played = 0;
        if (m_clock.isValid())
            m_clock.restart();
    }
    m_last = job->last;
    if (!job->image.isNull()) {
        const bool first = m_image.isNull();
        m_image = job->image;
        m_changed = true;
        ++m_pictures;
        update();
        if (first)
            Q_EMIT drawnChanged();
    }
    if (job->end) {
        release();
        setFinished(true);
        return;
    }
    schedule();
}

void StickerAnimation::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickItem::geometryChange(now, before);
    schedule();
    update();
}

QSGNode *StickerAnimation::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGSimpleTextureNode *>(old);
    if (m_image.isNull()) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = new QSGSimpleTextureNode;
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_changed = true;
    }
    if (m_changed) {
        node->setTexture(window()->createTextureFromImage(m_image));
        m_changed = false;
    }
    const qreal side = qMin(width(), height());
    node->setRect((width() - side) / 2, (height() - side) / 2, side, side);
    return node;
}
