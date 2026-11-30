#include "backend/VideoFrameBridge.h"

#include <QMetaObject>
#include <QMutexLocker>
#include <QPointer>
#include <QThread>

#include <utility>

VideoFrameBridge::VideoFrameBridge(AppSinkFrameSource *source, QObject *parent)
    : QObject(parent), m_source(source) {}

VideoFrameBridge::VideoFrameBridge(std::unique_ptr<AppSinkFrameSource> source, QObject *parent)
    : QObject(parent), m_ownedSource(std::move(source)), m_source(m_ownedSource.get()) {}

VideoFrameBridge::~VideoFrameBridge() {
    if (m_source) {
        m_source->setFrameAvailableCallback({});
    }
    QMutexLocker locker(&m_frameMutex);
    m_pendingFrame = QImage();
    m_deliveryScheduled = false;
}

void VideoFrameBridge::start() {
    if (m_started) return;
    m_started = true;
    if (m_source) {
        m_source->setFrameAvailableCallback([this]() { processFrame(); });
        m_source->start();
    }
}

void VideoFrameBridge::processFrame() {
    auto sample = m_source->pullSample();
    if (!sample) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "no_sample");
        return;
    }
    if (m_observation) m_observation->observe(VideoObservation::BridgeSample);
    if (sample->bytes.isEmpty() ||
        !VideoFrameLimits::dimensionsAreValid(sample->width, sample->height)) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "empty_or_dimensions");
        return;
    }
    if (sample->format != QStringLiteral("RGBA")) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "format");
        return;
    }
    const auto needed = VideoFrameLimits::checkedByteCount(
        sample->width, sample->height, sample->bytesPerLine);
    if (!needed) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "frame_layout");
        return;
    }
    if (sample->bytes.size() < *needed) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "buffer_size");
        return;
    }

    QImage frame(reinterpret_cast<const uchar *>(sample->bytes.constData()),
                 sample->width, sample->height,
                 sample->bytesPerLine, QImage::Format_RGBA8888);
    QImage copy = frame.copy();
    if (copy.isNull()) {
        if (m_observation) m_observation->observe(VideoObservation::BridgeRejected, "image_copy");
        return;
    }
    if (m_observation) m_observation->observe(VideoObservation::BridgeAccepted);
    queueFrameForDelivery(std::move(copy));
}

void VideoFrameBridge::queueFrameForDelivery(QImage frame) {
    if (QThread::currentThread() == thread()) {
        emit frameReady(std::move(frame));
        return;
    }

    bool shouldSchedule = false;
    {
        QMutexLocker locker(&m_frameMutex);
        m_pendingFrame = std::move(frame);
        if (!m_deliveryScheduled) {
            m_deliveryScheduled = true;
            shouldSchedule = true;
        }
    }

    if (shouldSchedule &&
        !QMetaObject::invokeMethod(this, &VideoFrameBridge::deliverPendingFrame,
                                   Qt::QueuedConnection)) {
        QMutexLocker locker(&m_frameMutex);
        m_pendingFrame = QImage();
        m_deliveryScheduled = false;
    }
}

void VideoFrameBridge::deliverPendingFrame() {
    QImage frame;
    {
        QMutexLocker locker(&m_frameMutex);
        frame = std::move(m_pendingFrame);
        m_pendingFrame = QImage();
    }

    if (!frame.isNull()) {
        QPointer<VideoFrameBridge> guard(this);
        emit frameReady(std::move(frame));
        if (!guard) return;
    }

    bool shouldSchedule = false;
    {
        QMutexLocker locker(&m_frameMutex);
        if (m_pendingFrame.isNull()) {
            m_deliveryScheduled = false;
        } else {
            shouldSchedule = true;
        }
    }

    if (shouldSchedule &&
        !QMetaObject::invokeMethod(this, &VideoFrameBridge::deliverPendingFrame,
                                   Qt::QueuedConnection)) {
        QMutexLocker locker(&m_frameMutex);
        m_pendingFrame = QImage();
        m_deliveryScheduled = false;
    }
}
