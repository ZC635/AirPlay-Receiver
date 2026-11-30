#pragma once

#include <QObject>
#include <QImage>
#include <QMutex>

#include <memory>

#include "backend/AppSinkFrameSource.h"
#include "diagnostics/VideoObservation.h"

class VideoFrameBridge : public QObject {
    Q_OBJECT

public:
    // Non-owning: caller must ensure source outlives this bridge.
    explicit VideoFrameBridge(AppSinkFrameSource *source, QObject *parent = nullptr);
    explicit VideoFrameBridge(std::unique_ptr<AppSinkFrameSource> source, QObject *parent = nullptr);
    ~VideoFrameBridge() override;
    void setVideoObservation(std::shared_ptr<VideoObservation> observation) { m_observation = std::move(observation); }
    void start();
    void processFrame();

signals:
    void frameReady(QImage frame);

private:
    void queueFrameForDelivery(QImage frame);
    void deliverPendingFrame();

    std::unique_ptr<AppSinkFrameSource> m_ownedSource;
    AppSinkFrameSource *m_source = nullptr;
    bool m_started = false;
    std::shared_ptr<VideoObservation> m_observation;
    // Cross-thread producers replace this slot. Queued wakeups contain no image.
    QMutex m_frameMutex;
    QImage m_pendingFrame;
    bool m_deliveryScheduled = false;
};
