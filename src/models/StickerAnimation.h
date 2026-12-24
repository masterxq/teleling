// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QQuickItem>
#include <QTimer>

#include <memory>

class StickerFile;

// Plays an animated sticker a few times and then rests on its first picture; play() starts again. Pictures are drawn by
// two threads for all stickers together, one picture at a time per sticker: a slow device skips some. While running is false
// nothing is drawn and no timer runs. Until the first picture (drawn: false), and for a broken file, the still picture is
// left to the user of this item.
class StickerAnimation : public QQuickItem
{
    Q_OBJECT
    // Path of the file, "" for none, and its format as from the core
    Q_PROPERTY(QString file READ file WRITE setFile NOTIFY fileChanged)
    Q_PROPERTY(QString format MEMBER m_format)
    // On screen, with the window in use: may move
    Q_PROPERTY(bool running READ running WRITE setRunning NOTIFY runningChanged)
    Q_PROPERTY(int loops MEMBER m_loops)
    Q_PROPERTY(bool drawn READ drawn NOTIFY drawnChanged)
    // Played as often as wanted
    Q_PROPERTY(bool finished READ finished NOTIFY finishedChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged)
    // Pictures drawn so far (tests)
    Q_PROPERTY(int pictures READ pictures CONSTANT)

public:
    explicit StickerAnimation(QQuickItem *parent = nullptr);
    ~StickerAnimation() override;

    QString file() const { return m_file; }
    void setFile(const QString &file);
    bool running() const { return m_running; }
    void setRunning(bool running);
    bool drawn() const { return !m_image.isNull(); }
    bool finished() const { return m_finished; }
    bool failed() const { return m_failed; }
    int pictures() const { return m_pictures; }
    Q_INVOKABLE void play();

Q_SIGNALS:
    void fileChanged();
    void runningChanged();
    void drawnChanged();
    void finishedChanged();
    void failedChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    struct Job;
    void schedule();
    void step();
    void show(const std::shared_ptr<Job> &job);
    void setFinished(bool finished);
    void release();

    QString m_file;
    QString m_format;
    std::shared_ptr<StickerFile> m_open;
    std::shared_ptr<Job> m_job; // on its way
    QImage m_image;
    QTimer m_timer;
    QElapsedTimer m_clock; // valid while it plays
    qint64 m_played = 0; // ms before the last pause
    qint64 m_last = -1;
    int m_loops = 3;
    int m_pictures = 0;
    bool m_running = false;
    bool m_finished = false;
    bool m_failed = false;
    bool m_changed = false;
};
