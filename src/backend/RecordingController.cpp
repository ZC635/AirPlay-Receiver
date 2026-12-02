#include "backend/RecordingController.h"

#include "backend/GstSampleQueue.h"
#include "backend/RecordingTimeline.h"
#include "backend/RecordingVideoSample.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QTimer>

#include <gst/gst.h>

#include <chrono>
#include <deque>
#include <exception>
#include <limits>
#include <mutex>
#include <utility>

namespace {

QString exceptionError(const QString &operation)
{
    try {
        throw;
    } catch (const std::exception &exception) {
        return QStringLiteral("%1 failed: %2").arg(operation,
                                                   QString::fromUtf8(exception.what()));
    } catch (...) {
        return QStringLiteral("%1 failed with an unknown exception").arg(operation);
    }
}

bool parseVideoDescription(GstSample *sample,
                           RecordingVideoDescription *description,
                           gsize *bufferBytes = nullptr)
{
    if (!sample || !description) return false;
    GstCaps *caps = gst_sample_get_caps(sample);
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (!caps || gst_caps_is_empty(caps) || gst_caps_is_any(caps) || !buffer ||
        !GST_BUFFER_PTS_IS_VALID(buffer) || GST_BUFFER_PTS(buffer) > G_MAXINT64) {
        return false;
    }
    const GstStructure *structure = gst_caps_get_structure(caps, 0);
    if (!structure ||
        g_strcmp0(gst_structure_get_name(structure), "video/x-raw") != 0) {
        return false;
    }
    const char *format = gst_structure_get_string(structure, "format");
    if (!format || g_strcmp0(format, "RGBA") != 0) return false;

    RecordingVideoDescription parsed;
    if (!gst_structure_get_int(structure, "width", &parsed.width) ||
        !gst_structure_get_int(structure, "height", &parsed.height)) {
        return false;
    }
    if (!gst_structure_get_fraction(structure, "framerate", &parsed.fpsNumerator,
                                    &parsed.fpsDenominator)) {
        parsed.fpsNumerator = 0;
        parsed.fpsDenominator = 1;
    }
    if (!gst_structure_get_fraction(structure, "pixel-aspect-ratio",
                                    &parsed.pixelAspectNumerator,
                                    &parsed.pixelAspectDenominator)) {
        parsed.pixelAspectNumerator = 1;
        parsed.pixelAspectDenominator = 1;
    }
    RecordingVideoBufferLayout layout;
    if (!recordingVideoBufferLayout(buffer, parsed.width, parsed.height,
                                    &layout)) {
        return false;
    }
    *description = parsed;
    if (bufferBytes) *bufferBytes = layout.bufferBytes;
    return true;
}

bool videoDescriptionFitsEnvelope(const RecordingVideoDescription &description,
                                  const RecordingVideoResourceEnvelope &envelope)
{
    return recordingVideoDimensionsFitEnvelope(description.width, description.height, envelope) &&
           recordingVideoFrameRateFitsEnvelope(description.fpsNumerator,
                                               description.fpsDenominator, envelope);
}

bool isAudioSample(GstSample *sample)
{
    if (!sample) return false;
    GstCaps *caps = gst_sample_get_caps(sample);
    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (!caps || gst_caps_is_empty(caps) || gst_caps_is_any(caps) || !buffer ||
        !GST_BUFFER_PTS_IS_VALID(buffer) || GST_BUFFER_PTS(buffer) > G_MAXINT64) {
        return false;
    }
    const GstStructure *structure = gst_caps_get_structure(caps, 0);
    return structure &&
           g_strcmp0(gst_structure_get_name(structure), "audio/x-raw") == 0;
}

qint64 samplePts(GstSample *sample)
{
    GstBuffer *buffer = sample ? gst_sample_get_buffer(sample) : nullptr;
    return buffer && GST_BUFFER_PTS_IS_VALID(buffer) && GST_BUFFER_PTS(buffer) <= G_MAXINT64
        ? static_cast<qint64>(GST_BUFFER_PTS(buffer)) : -1;
}

QString ensureOutputDirectory(const QString &directory)
{
    if (directory.trimmed().isEmpty()) {
        return QStringLiteral("Recording output directory is empty");
    }
    const QString absolutePath = QDir(directory).absolutePath();
    if (!QDir().mkpath(absolutePath) || !QFileInfo(absolutePath).isDir()) {
        return QStringLiteral("Could not create recording output directory \"%1\"")
            .arg(absolutePath);
    }
    if (!QFileInfo(absolutePath).isWritable()) {
        return QStringLiteral("Recording output directory is not writable: \"%1\"")
            .arg(absolutePath);
    }
    return {};
}

RecordingPipelineSession realPipelineSession()
{
    auto pipeline = std::make_shared<GstRecordingPipeline>();
    RecordingPipelineSession session;
    session.start = [pipeline](const GstRecordingPipelineConfig &config,
                               GstSample *sample, QString *error) {
        return pipeline->start(config, sample, error);
    };
    session.pushVideo = [pipeline](GstSample *sample, qint64 pts, QString *error) {
        return pipeline->pushVideo(sample, pts, error);
    };
    session.pushAudio = [pipeline](GstSample *sample, qint64 pts, QString *error) {
        return pipeline->pushAudio(sample, pts, error);
    };
    session.pushBlackFrame = [pipeline](qint64 pts, QString *error) {
        return pipeline->pushBlackFrame(pts, error);
    };
    session.finalize = [pipeline](int deadline, const std::atomic_bool &cancelled) {
        return pipeline->finalize(deadline, cancelled);
    };
    session.abort = [pipeline] { pipeline->abort(); };
    return session;
}

RecordingControllerHooks completedHooks(RecordingControllerHooks hooks)
{
    if (!hooks.probeCapabilities) {
        hooks.probeCapabilities = [] { return GstRecordingPipeline::probeCapabilities(); };
    }
    if (!hooks.ensureOutputDirectory) hooks.ensureOutputDirectory = ensureOutputDirectory;
    if (!hooks.cleanupStaleTemporaryFiles) {
        hooks.cleanupStaleTemporaryFiles = RecordingFileTransaction::cleanupStaleTemporaryFiles;
    }
    if (!hooks.reserve) hooks.reserve = RecordingFileTransaction::reserve;
    if (!hooks.commit) hooks.commit = RecordingFileTransaction::commit;
    if (!hooks.discard) hooks.discard = RecordingFileTransaction::discard;
    if (!hooks.now) hooks.now = [] { return QDateTime::currentDateTime(); };
    if (!hooks.uuid) hooks.uuid = [] { return QUuid::createUuid(); };
    if (!hooks.monotonicNanoseconds) {
        hooks.monotonicNanoseconds = [] {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        };
    }
    if (!hooks.createPipeline) hooks.createPipeline = realPipelineSession;
    if (!hooks.removeOwnedFinal) {
        hooks.removeOwnedFinal = [](const QString &path) {
            return path.isEmpty() || !QFileInfo::exists(path) || QFile::remove(path);
        };
    }
    return hooks;
}

} // namespace

class RecordingControllerPrivate;

struct VideoEnvelope {
    GstSample *sample = nullptr;
    qint64 arrivalNanoseconds = -1;
    gsize bufferBytes = 0;
    RecordingVideoDescription changedDescription{};
    quint64 dimensionChangeGeneration = 0;
};

class VideoEnvelopeQueue final {
public:
    explicit VideoEnvelopeQueue(qsizetype capacity)
        : m_capacity(capacity)
    {
    }

    ~VideoEnvelopeQueue()
    {
        clear();
    }

    bool tryPushBorrowed(GstSample *sample, qint64 arrivalNanoseconds,
                         gsize bufferBytes, quint64 byteCapacity,
                         const RecordingVideoDescription &description) noexcept
    {
        if (!sample || arrivalNanoseconds < 0 || bufferBytes == 0 ||
            m_capacity <= 0 || byteCapacity == 0) {
            return false;
        }
        QMutexLocker locker(&m_mutex);
        if (static_cast<qsizetype>(m_samples.size()) >= m_capacity ||
            m_queuedBytes > byteCapacity ||
            static_cast<quint64>(bufferBytes) > byteCapacity - m_queuedBytes) {
            return false;
        }
        GstSample *retained = gst_sample_ref(sample);
        try {
            m_samples.push_back({retained, arrivalNanoseconds, bufferBytes});
        } catch (...) {
            gst_sample_unref(retained);
            return false;
        }
        m_queuedBytes += static_cast<quint64>(bufferBytes);
        if (m_firstFrameWidth == 0) {
            m_firstFrameWidth = description.width;
            m_firstFrameHeight = description.height;
        }
        return true;
    }

    bool tryPushDimensionChange(const RecordingVideoDescription &description,
                                quint64 generation) noexcept
    {
        QMutexLocker locker(&m_mutex);
        if (m_firstFrameWidth == 0 ||
            (m_firstFrameWidth == description.width && m_firstFrameHeight == description.height)) {
            return false;
        }
        if (m_hasPendingDimensionChange) return true;

        // Reserve one FIFO entry for this boundary even when the frame queue is full.
        try {
            m_samples.push_back({nullptr, -1, 0, description, generation});
        } catch (...) {
            return false;
        }
        m_hasPendingDimensionChange = true;
        return true;
    }

    VideoEnvelope tryPopOwned()
    {
        QMutexLocker locker(&m_mutex);
        if (m_samples.empty()) return {};
        const VideoEnvelope sample = m_samples.front();
        m_samples.pop_front();
        m_queuedBytes -= static_cast<quint64>(sample.bufferBytes);
        if (sample.dimensionChangeGeneration != 0) m_hasPendingDimensionChange = false;
        return sample;
    }

    void clear()
    {
        std::deque<VideoEnvelope> samples;
        {
            QMutexLocker locker(&m_mutex);
            samples.swap(m_samples);
            m_queuedBytes = 0;
            m_firstFrameWidth = 0;
            m_firstFrameHeight = 0;
            m_hasPendingDimensionChange = false;
        }
        for (const VideoEnvelope &sample : samples) {
            if (sample.sample) gst_sample_unref(sample.sample);
        }
    }

    qsizetype size() const
    {
        QMutexLocker locker(&m_mutex);
        return static_cast<qsizetype>(m_samples.size());
    }

private:
    const qsizetype m_capacity;
    mutable QMutex m_mutex;
    std::deque<VideoEnvelope> m_samples;
    quint64 m_queuedBytes = 0;
    int m_firstFrameWidth = 0;
    int m_firstFrameHeight = 0;
    bool m_hasPendingDimensionChange = false;
};

class RecordingWorker final : public QObject {
public:
    RecordingWorker(RecordingController *owner,
                    VideoEnvelopeQueue *videoQueue,
                    GstSampleQueue *audioQueue,
                    QMutex *queueGate,
                    std::atomic_bool *drainScheduled,
                    std::atomic_bool *accepting,
                    std::atomic_bool *cancelled,
                    RecordingControllerHooks hooks)
        : m_owner(owner),
          m_videoQueue(videoQueue),
          m_audioQueue(audioQueue),
          m_queueGate(queueGate),
          m_drainScheduled(drainScheduled),
          m_accepting(accepting),
          m_cancelled(cancelled),
          m_hooks(std::move(hooks))
    {
    }

    GstRecordingCapabilityResult probeCapabilities()
    {
        try {
            return m_hooks.probeCapabilities();
        } catch (...) {
            return {false, {},
                    exceptionError(QStringLiteral("Recording capability probe"))};
        }
    }

    QString begin(const RecordingFileReservation &reservation,
                  const QString &preferredEncoder,
                  RecordingVideoResourceEnvelope videoEnvelope,
                  quint64 generation)
    {
        if (!prepareOwnedFinalForNewSession()) {
            try { m_hooks.discard(reservation); } catch (...) {}
            return QStringLiteral("Could not remove a previously owned recording file");
        }
        cleanupPipeline();
        clearQueues();
        m_reservation = reservation;
        m_preferredEncoder = preferredEncoder;
        m_videoEnvelope = videoEnvelope;
        m_generation = generation;
        m_timeline = RecordingTimeline{};
        m_pipelineStarted = false;
        m_active = true;
        m_finalizing = false;
        m_warning.clear();
        if (!m_blackTimer) {
            m_blackTimer = new QTimer(this);
            m_blackTimer->setInterval(20);
            m_blackTimer->setTimerType(Qt::PreciseTimer);
            QObject::connect(m_blackTimer, &QTimer::timeout, this,
                             [this] { pollBlackFrames(); });
        }
        m_blackTimer->start();
        try {
            m_pipeline = m_hooks.createPipeline();
        } catch (...) {
            const QString error = exceptionError(QStringLiteral("Recording pipeline factory"));
            try { m_hooks.discard(m_reservation); } catch (...) {}
            resetSession();
            return error;
        }
        if (!m_pipeline.start || !m_pipeline.pushVideo || !m_pipeline.pushAudio ||
            !m_pipeline.pushBlackFrame || !m_pipeline.finalize || !m_pipeline.abort) {
            try { m_hooks.discard(m_reservation); } catch (...) {}
            resetSession();
            return QStringLiteral("Recording pipeline factory returned an incomplete session");
        }
        return {};
    }

    void drain()
    {
        if (!m_active || m_finalizing) {
            clearQueues();
            finishDrainScheduling();
            return;
        }

        bool dimensionBoundary = false;
        int processed = 0;
        while (m_active && !m_finalizing && processed < DrainBatchSize) {
            bool madeProgress = false;
            VideoEnvelope video = m_videoQueue->tryPopOwned();
            if (video.sample || video.dimensionChangeGeneration != 0) {
                dimensionBoundary = processVideoEnvelope(video);
                ++processed;
                madeProgress = true;
                if (dimensionBoundary || !m_active || m_finalizing ||
                    processed >= DrainBatchSize) {
                    break;
                }
            }

            GstSample *audio = m_pipelineStarted
                ? m_audioQueue->tryPopOwned() : nullptr;
            if (audio) {
                processAudio(audio);
                gst_sample_unref(audio);
                ++processed;
                madeProgress = true;
            }
            if (!madeProgress) break;
        }
        if (dimensionBoundary && m_active && !m_finalizing) {
            clearQueues();
            finalizeActiveSession();
        }
        finishDrainScheduling();
    }

    void finalize(quint64 generation, QString warning = {})
    {
        if (!m_active || m_finalizing || generation != m_generation) return;
        try {
            if (m_hooks.workerFinalizeEntered) m_hooks.workerFinalizeEntered();
        } catch (...) {
        }
        m_warning = std::move(warning);
        drainQueuedSnapshot();
        if (!m_active || m_finalizing) return;
        finalizeActiveSession();
    }

private:
    static constexpr int DrainBatchSize = 4;

    void finalizeActiveSession()
    {
        if (!m_active || m_finalizing) return;
        m_finalizing = true;
        clearQueues();

        if (!m_pipelineStarted) {
            failSession(QStringLiteral("No valid video sample arrived after recording Start"));
            return;
        }

        GstRecordingFinalizeResult result;
        try {
            result = m_pipeline.finalize(
                RecordingController::FinalizeDeadlineMilliseconds, *m_cancelled);
        } catch (...) {
            result = {false, exceptionError(QStringLiteral("Recording finalization"))};
        }
        if (m_cancelled->load(std::memory_order_acquire)) {
            discardOwnedSession();
            return;
        }
        if (!result.success) {
            failSession(result.error.isEmpty()
                            ? QStringLiteral("Recording finalization failed") : result.error);
            return;
        }

        QString commitError;
        try {
            commitError = m_hooks.commit(m_reservation);
        } catch (...) {
            commitError = exceptionError(QStringLiteral("Recording commit"));
        }
        if (!commitError.isEmpty()) {
            failSession(commitError);
            return;
        }
        m_ownedFinal = m_reservation.finalPath;
        m_ownedFinalAwaitingAcknowledgement = true;
        if (m_cancelled->load(std::memory_order_acquire)) {
            m_ownedFinalAwaitingAcknowledgement = false;
            removeExplicitOwnedFinal();
            resetSession();
            return;
        }

        const RecordingResult recordingResult{m_ownedFinal, m_warning};
        const quint64 completedGeneration = m_generation;
        resetSession();
        if (m_owner) {
            QPointer<RecordingController> owner = m_owner;
            QMetaObject::invokeMethod(owner, [owner, completedGeneration, recordingResult] {
                if (owner) owner->handleWorkerFinished(completedGeneration, recordingResult);
            }, Qt::QueuedConnection);
        }
    }

public:
    void discardSynchronously(quint64 generation)
    {
        if (generation != m_generation && !m_active && m_ownedFinal.isEmpty()) {
            clearQueues();
            return;
        }
        discardOwnedSession();
    }

    void failUnfinalizable(quint64 generation, const QString &error)
    {
        if (!m_active || generation != m_generation) return;
        m_finalizing = true;
        failSession(error);
    }

    void acknowledgeCommittedFinal()
    {
        if (!m_active && m_ownedFinalAwaitingAcknowledgement) {
            m_ownedFinal.clear();
            m_ownedFinalAwaitingAcknowledgement = false;
        }
    }

    void shutdown()
    {
        discardOwnedSession();
        clearQueues();
    }

private:
    void pollBlackFrames()
    {
        if (!m_active || m_finalizing || !m_pipelineStarted) return;
        if (m_videoQueue->size() > 0) return;
        qint64 now = -1;
        try {
            now = m_hooks.monotonicNanoseconds();
        } catch (...) {
            failSession(exceptionError(QStringLiteral("Recording clock")));
            return;
        }
        const QVector<qint64> frames = m_timeline.blackFramePts(now);
        for (qint64 pts : frames) {
            QString error;
            bool pushed = false;
            try {
                pushed = m_pipeline.pushBlackFrame &&
                         m_pipeline.pushBlackFrame(pts, &error);
            } catch (...) {
                error = exceptionError(QStringLiteral("Black-frame recording push"));
            }
            if (!pushed) {
                failSession(error.isEmpty()
                                ? QStringLiteral("Black-frame recording push failed")
                                : error);
                return;
            }
        }
    }

    bool processVideoEnvelope(const VideoEnvelope &video)
    {
        if (!video.sample) {
            return video.dimensionChangeGeneration == m_generation &&
                   processDimensionChange(video.changedDescription);
        }
        const bool dimensionBoundary = processVideo(video.sample, video.arrivalNanoseconds);
        gst_sample_unref(video.sample);
        return dimensionBoundary;
    }

    bool processDimensionChange(const RecordingVideoDescription &description)
    {
        if (!m_pipelineStarted || !m_timeline.dimensionsChanged(description)) return false;
        m_accepting->store(false, std::memory_order_release);
        m_warning = QStringLiteral("Recording saved because video dimensions changed; saved file: %1")
                        .arg(m_reservation.finalPath);
        notifyFinalizing();
        return true;
    }

    bool processVideo(GstSample *sample, qint64 arrival)
    {
        RecordingVideoDescription description;
        if (!parseVideoDescription(sample, &description) ||
            !videoDescriptionFitsEnvelope(description, m_videoEnvelope)) return false;
        const qint64 pts = samplePts(sample);
        if (arrival < 0) return false;

        if (!m_pipelineStarted) {
            if (!m_timeline.start(pts, description, arrival,
                                  m_videoEnvelope.maximumFrameRate)) {
                return false;
            }
            const RecordingVideoDescription locked = m_timeline.lockedDescription();
            const double fps = static_cast<double>(locked.fpsNumerator) /
                               static_cast<double>(locked.fpsDenominator);
            GstRecordingPipelineConfig config;
            config.videoSpoolPath = m_reservation.videoSpoolPath;
            config.audioSpoolPath = m_reservation.audioSpoolPath;
            config.temporaryMp4Path = m_reservation.temporaryMp4Path;
            config.video = locked;
            config.videoBitrateBitsPerSecond = recordingVideoBitrateBitsPerSecond(
                locked.width, locked.height, fps);
            config.preferredEncoder = m_preferredEncoder;
            QString error;
            bool started = false;
            try {
                started = m_pipeline.start && m_pipeline.start(config, sample, &error);
            } catch (...) {
                error = exceptionError(QStringLiteral("Recording pipeline Start"));
            }
            if (!started) {
                failSession(error.isEmpty() ? QStringLiteral("Recording pipeline Start failed")
                                            : error);
                return false;
            }
            m_pipelineStarted = true;
            (void)m_timeline.normalizeVideo(pts, arrival);
            return false;
        }

        if (processDimensionChange(description)) return true;
        const std::optional<qint64> normalized = m_timeline.normalizeVideo(pts, arrival);
        if (!normalized.has_value()) return false;
        QString error;
        bool pushed = false;
        try {
            pushed = m_pipeline.pushVideo && m_pipeline.pushVideo(sample, *normalized, &error);
        } catch (...) {
            error = exceptionError(QStringLiteral("Video recording push"));
        }
        if (!pushed) failSession(error.isEmpty() ? QStringLiteral("Video recording push failed")
                                                 : error);
        return false;
    }

    void processAudio(GstSample *sample)
    {
        if (!m_pipelineStarted) return;
        const std::optional<qint64> normalized = m_timeline.normalizeAudio(samplePts(sample));
        if (!normalized.has_value()) return;
        QString error;
        bool pushed = false;
        try {
            pushed = m_pipeline.pushAudio && m_pipeline.pushAudio(sample, *normalized, &error);
        } catch (...) {
            error = exceptionError(QStringLiteral("Audio recording push"));
        }
        if (!pushed) failSession(error.isEmpty() ? QStringLiteral("Audio recording push failed")
                                                 : error);
    }

    void drainQueuedSnapshot()
    {
        qsizetype videosRemaining = m_videoQueue->size();
        qsizetype audiosRemaining = m_audioQueue->size();
        bool dimensionBoundary = false;
        while (m_active && !m_finalizing &&
               (videosRemaining > 0 || audiosRemaining > 0)) {
            if (videosRemaining > 0) {
                VideoEnvelope video = m_videoQueue->tryPopOwned();
                --videosRemaining;
                if (video.sample || video.dimensionChangeGeneration != 0) {
                    dimensionBoundary = processVideoEnvelope(video);
                }
                if (dimensionBoundary || !m_active || m_finalizing) break;
            }
            if (audiosRemaining > 0) {
                GstSample *audio = m_audioQueue->tryPopOwned();
                --audiosRemaining;
                if (audio) {
                    processAudio(audio);
                    gst_sample_unref(audio);
                }
            }
        }
        clearQueues();
    }

    void finishDrainScheduling()
    {
        m_drainScheduled->store(false, std::memory_order_release);
        const bool processable = m_videoQueue->size() > 0 ||
                                 (m_pipelineStarted && m_audioQueue->size() > 0);
        if (processable &&
            m_active && !m_finalizing) {
            bool expected = false;
            if (m_drainScheduled->compare_exchange_strong(
                    expected, true, std::memory_order_acq_rel)) {
                try {
                    if (m_hooks.drainInvocationScheduled) {
                        m_hooks.drainInvocationScheduled();
                    }
                } catch (...) {
                }
                QMetaObject::invokeMethod(this, [this] { drain(); }, Qt::QueuedConnection);
            }
        }
        try {
            if (m_hooks.workerDrainCompleted) m_hooks.workerDrainCompleted();
        } catch (...) {
        }
    }

    void notifyFinalizing()
    {
        if (!m_owner) return;
        QPointer<RecordingController> owner = m_owner;
        const quint64 generation = m_generation;
        const QString warning = m_warning;
        QMetaObject::invokeMethod(owner, [owner, generation, warning] {
            if (owner) owner->handleWorkerFinalizing(generation, warning);
        }, Qt::QueuedConnection);
    }

    void failSession(const QString &error)
    {
        const quint64 failedGeneration = m_generation;
        m_accepting->store(false, std::memory_order_release);
        if (!m_finalizing) {
            m_finalizing = true;
            notifyFinalizing();
        }
        cleanupPipeline();
        try {
            if (m_active) m_hooks.discard(m_reservation);
        } catch (...) {
        }
        resetSession();
        if (m_cancelled->load(std::memory_order_acquire)) return;
        if (m_owner) {
            QPointer<RecordingController> owner = m_owner;
            QMetaObject::invokeMethod(owner, [owner, failedGeneration, error] {
                if (owner) owner->handleWorkerFailed(failedGeneration, error);
            }, Qt::QueuedConnection);
        }
    }

    void cleanupPipeline()
    {
        if (m_pipeline.abort) {
            try { m_pipeline.abort(); } catch (...) {}
        }
        m_pipeline = {};
        m_pipelineStarted = false;
    }

    bool removeExplicitOwnedFinal()
    {
        if (m_ownedFinal.isEmpty()) return true;
        for (int attempt = 0; attempt < 2; ++attempt) {
            bool removed = false;
            try {
                removed = m_hooks.removeOwnedFinal(m_ownedFinal);
            } catch (...) {
            }
            if (removed) {
                m_ownedFinal.clear();
                m_ownedFinalAwaitingAcknowledgement = false;
                return true;
            }
        }
        return false;
    }

    bool prepareOwnedFinalForNewSession()
    {
        if (m_ownedFinal.isEmpty()) return true;
        if (m_ownedFinalAwaitingAcknowledgement) {
            m_ownedFinal.clear();
            m_ownedFinalAwaitingAcknowledgement = false;
            return true;
        }
        return removeExplicitOwnedFinal();
    }

    void clearQueues()
    {
        QMutexLocker locker(m_queueGate);
        m_videoQueue->clear();
        m_audioQueue->clear();
    }

    void discardOwnedSession()
    {
        cleanupPipeline();
        if (m_active) {
            try { m_hooks.discard(m_reservation); } catch (...) {}
        }
        m_ownedFinalAwaitingAcknowledgement = false;
        removeExplicitOwnedFinal();
        resetSession();
        clearQueues();
        m_drainScheduled->store(false, std::memory_order_release);
    }

    void resetSession()
    {
        if (m_blackTimer) m_blackTimer->stop();
        m_active = false;
        m_finalizing = false;
        m_pipelineStarted = false;
        m_timeline = RecordingTimeline{};
        m_pipeline = {};
        m_reservation = {};
        m_preferredEncoder.clear();
        m_warning.clear();
    }

    QPointer<RecordingController> m_owner;
    VideoEnvelopeQueue *m_videoQueue;
    GstSampleQueue *m_audioQueue;
    QMutex *m_queueGate;
    std::atomic_bool *m_drainScheduled;
    std::atomic_bool *m_accepting;
    std::atomic_bool *m_cancelled;
    RecordingControllerHooks m_hooks;
    RecordingPipelineSession m_pipeline;
    RecordingFileReservation m_reservation;
    RecordingTimeline m_timeline;
    QString m_preferredEncoder;
    QString m_warning;
    QString m_ownedFinal;
    bool m_ownedFinalAwaitingAcknowledgement = false;
    RecordingVideoResourceEnvelope m_videoEnvelope;
    quint64 m_generation = 0;
    bool m_active = false;
    bool m_pipelineStarted = false;
    bool m_finalizing = false;
    QTimer *m_blackTimer = nullptr;
};

class RecordingControllerPrivate {
public:
    explicit RecordingControllerPrivate(RecordingVideoResourceEnvelope envelope,
                                        RecordingControllerHooks suppliedHooks)
        : maximumVideoWidth(envelope.maximumWidth),
          maximumVideoHeight(envelope.maximumHeight),
          maximumFrameRate(envelope.maximumFrameRate),
          activeMaximumVideoWidth(envelope.maximumWidth),
          activeMaximumVideoHeight(envelope.maximumHeight),
          activeMaximumFrameRate(envelope.maximumFrameRate),
          hooks(completedHooks(std::move(suppliedHooks))),
          videoQueue(RecordingController::VideoQueueCapacity),
          audioQueue(RecordingController::AudioQueueCapacity)
    {
    }

    RecordingVideoResourceEnvelope currentVideoEnvelope() const noexcept
    {
        return {maximumVideoWidth.load(std::memory_order_acquire),
                maximumVideoHeight.load(std::memory_order_acquire),
                maximumFrameRate.load(std::memory_order_acquire)};
    }

    RecordingVideoResourceEnvelope activeVideoEnvelope() const noexcept
    {
        return {activeMaximumVideoWidth.load(std::memory_order_acquire),
                activeMaximumVideoHeight.load(std::memory_order_acquire),
                activeMaximumFrameRate.load(std::memory_order_acquire)};
    }

    void setCurrentVideoEnvelope(const RecordingVideoResourceEnvelope &envelope) noexcept
    {
        maximumVideoWidth.store(envelope.maximumWidth, std::memory_order_release);
        maximumVideoHeight.store(envelope.maximumHeight, std::memory_order_release);
        maximumFrameRate.store(envelope.maximumFrameRate, std::memory_order_release);
    }

    void lockActiveVideoEnvelope(const RecordingVideoResourceEnvelope &envelope) noexcept
    {
        activeMaximumVideoWidth.store(envelope.maximumWidth, std::memory_order_release);
        activeMaximumVideoHeight.store(envelope.maximumHeight, std::memory_order_release);
        activeMaximumFrameRate.store(envelope.maximumFrameRate, std::memory_order_release);
    }

    void clearQueues()
    {
        QMutexLocker locker(&queueGate);
        videoQueue.clear();
        audioQueue.clear();
    }

    void closeAcceptance()
    {
        acceptingGeneration.store(0, std::memory_order_release);
        accepting.store(false, std::memory_order_release);
    }

    void openAcceptance(quint64 generationToken)
    {
        acceptingGeneration.store(generationToken, std::memory_order_release);
        accepting.store(true, std::memory_order_release);
    }

    std::atomic<int> maximumVideoWidth;
    std::atomic<int> maximumVideoHeight;
    std::atomic<int> maximumFrameRate;
    std::atomic<int> activeMaximumVideoWidth;
    std::atomic<int> activeMaximumVideoHeight;
    std::atomic<int> activeMaximumFrameRate;
    RecordingControllerHooks hooks;
    QMutex queueGate;
    VideoEnvelopeQueue videoQueue;
    GstSampleQueue audioQueue;
    QThread workerThread;
    RecordingWorker *worker = nullptr;
    std::atomic_bool available{false};
    std::atomic<RecordingState> state{RecordingState::Idle};
    std::atomic_bool accepting{false};
    std::atomic<quint64> acceptingGeneration{0};
    std::atomic_bool cancelled{false};
    std::atomic_bool drainScheduled{false};
    quint64 generation = 0;
    QSet<QString> cleanedDirectories;
};

RecordingController::RecordingController(int negotiatedFrameRate,
                                         RecordingControllerHooks hooks,
                                         QObject *parent)
    : RecordingController(1920, 1080, negotiatedFrameRate,
                          std::move(hooks), parent)
{
}

RecordingController::RecordingController(int maximumVideoWidth,
                                         int maximumVideoHeight,
                                         int negotiatedFrameRate,
                                         RecordingControllerHooks hooks,
                                         QObject *parent)
    : QObject(parent),
      d(std::make_unique<RecordingControllerPrivate>(
          recordingVideoResourceEnvelope(maximumVideoWidth, maximumVideoHeight,
                                         negotiatedFrameRate),
          std::move(hooks)))
{
    qRegisterMetaType<RecordingState>();
    qRegisterMetaType<RecordingResult>();
    d->worker = new RecordingWorker(this, &d->videoQueue, &d->audioQueue,
                                    &d->queueGate,
                                    &d->drainScheduled, &d->accepting,
                                    &d->cancelled, d->hooks);
    d->worker->moveToThread(&d->workerThread);
    d->workerThread.start();
}

RecordingController::~RecordingController()
{
    discard();
    if (d->workerThread.isRunning() && d->worker) {
        QMetaObject::invokeMethod(d->worker, [worker = d->worker] {
            worker->shutdown();
            delete worker;
        }, Qt::BlockingQueuedConnection);
        d->worker = nullptr;
        d->workerThread.quit();
        d->workerThread.wait();
    }
}

bool RecordingController::available() const
{
    return d->available.load(std::memory_order_acquire);
}

RecordingState RecordingController::state() const
{
    return d->state.load(std::memory_order_acquire);
}

RecordingStartResult RecordingController::start(const RecordingOptions &options)
{
    if (state() != RecordingState::Idle) {
        return {false, QStringLiteral("A recording is already active or being finalized")};
    }
    if (!available()) {
        return {false, QStringLiteral("No recordable mirrored video is available")};
    }
    if (options.format != RecordingFormat::Mp4) {
        return {false, QStringLiteral("Unsupported recording format")};
    }
    if (options.outputDirectory.trimmed().isEmpty()) {
        return {false, QStringLiteral("Recording output directory is empty")};
    }

    GstRecordingCapabilityResult capability;
    QMetaObject::invokeMethod(d->worker, [worker = d->worker, &capability] {
        capability = worker->probeCapabilities();
    }, Qt::BlockingQueuedConnection);
    if (!capability.available) {
        return {false, capability.error.isEmpty()
                           ? QStringLiteral("Recording capability is unavailable")
                           : capability.error};
    }

    QString directoryError;
    try {
        directoryError = d->hooks.ensureOutputDirectory(options.outputDirectory);
    } catch (...) {
        directoryError = exceptionError(QStringLiteral("Recording directory validation"));
    }
    if (!directoryError.isEmpty()) return {false, directoryError};

    const QString absoluteDirectory = QDir(options.outputDirectory).absolutePath();
    const QString directoryKey = QDir::cleanPath(absoluteDirectory).toLower();
    if (!d->cleanedDirectories.contains(directoryKey)) {
        try {
            (void)d->hooks.cleanupStaleTemporaryFiles(absoluteDirectory);
        } catch (...) {
        }
        d->cleanedDirectories.insert(directoryKey);
    }

    RecordingFileReservationResult reservationResult;
    try {
        reservationResult = d->hooks.reserve(
            absoluteDirectory, d->hooks.now(), d->hooks.uuid());
    } catch (...) {
        return {false, exceptionError(QStringLiteral("Recording file reservation"))};
    }
    if (!reservationResult.reservation.has_value()) {
        return {false, reservationResult.error.isEmpty()
                           ? QStringLiteral("Recording file reservation failed")
                           : reservationResult.error};
    }

    d->closeAcceptance();
    d->cancelled.store(false, std::memory_order_release);
    d->clearQueues();
    d->drainScheduled.store(false, std::memory_order_release);
    const RecordingVideoResourceEnvelope videoEnvelope = d->currentVideoEnvelope();
    if (!recordingVideoResourceEnvelopeIsValid(videoEnvelope) ||
        recordingVideoEnvelopeByteLimit(videoEnvelope) == 0) {
        try { d->hooks.discard(*reservationResult.reservation); } catch (...) {}
        return {false, QStringLiteral("Configured recording video envelope is invalid")};
    }
    d->lockActiveVideoEnvelope(videoEnvelope);
    const quint64 generation = ++d->generation;
    QString workerBeginError;
    QMetaObject::invokeMethod(d->worker,
        [worker = d->worker, reservation = *reservationResult.reservation,
         preferred = capability.preferredEncoder,
         videoEnvelope, generation, &workerBeginError] {
            workerBeginError = worker->begin(reservation, preferred,
                                             videoEnvelope, generation);
        }, Qt::BlockingQueuedConnection);
    if (!workerBeginError.isEmpty()) return {false, workerBeginError};
    if (d->cancelled.load(std::memory_order_acquire)) {
        return {false, QStringLiteral("Recording Start was cancelled")};
    }
    d->state.store(RecordingState::Recording, std::memory_order_release);
    d->openAcceptance(generation);
    emit stateChanged(RecordingState::Recording);
    return {true, {}};
}

void RecordingController::setVideoResourceEnvelope(int maximumVideoWidth,
                                                   int maximumVideoHeight,
                                                   int maximumFrameRate)
{
    Q_ASSERT(QThread::currentThread() == thread());
    const RecordingVideoResourceEnvelope envelope = recordingVideoResourceEnvelope(
        maximumVideoWidth, maximumVideoHeight, maximumFrameRate);
    if (recordingVideoResourceEnvelopeIsValid(envelope) &&
        recordingVideoEnvelopeByteLimit(envelope) > 0) {
        d->setCurrentVideoEnvelope(envelope);
    }
}

void RecordingController::setFallbackFrameRate(int frameRate)
{
    const RecordingVideoResourceEnvelope current = d->currentVideoEnvelope();
    setVideoResourceEnvelope(current.maximumWidth, current.maximumHeight, frameRate);
}

void RecordingController::stop()
{
    RecordingState expected = RecordingState::Recording;
    if (!d->state.compare_exchange_strong(
            expected, RecordingState::Finalizing, std::memory_order_acq_rel)) {
        return;
    }
    d->closeAcceptance();
    emit stateChanged(RecordingState::Finalizing);
    const quint64 generation = d->generation;
    QMetaObject::invokeMethod(d->worker,
        [worker = d->worker, generation] { worker->finalize(generation); },
        Qt::QueuedConnection);
}

void RecordingController::discard()
{
    const RecordingState prior = d->state.exchange(
        RecordingState::Idle, std::memory_order_acq_rel);
    d->closeAcceptance();
    const quint64 generation = d->generation;
    if (prior != RecordingState::Idle) {
        d->cancelled.store(true, std::memory_order_release);
        ++d->generation;
    }
    QMetaObject::invokeMethod(d->worker,
        [worker = d->worker, generation] { worker->discardSynchronously(generation); },
        Qt::BlockingQueuedConnection);
    d->clearQueues();
    d->drainScheduled.store(false, std::memory_order_release);
    if (prior != RecordingState::Idle) emit stateChanged(RecordingState::Idle);
}

void RecordingController::acknowledgeResult()
{
    QMetaObject::invokeMethod(d->worker,
        [worker = d->worker] { worker->acknowledgeCommittedFinal(); },
        Qt::QueuedConnection);
}

bool RecordingController::tryEnqueueVideoSample(GstSample *borrowedSample) noexcept
{
    RecordingVideoDescription description;
    gsize bufferBytes = 0;
    if (!parseVideoDescription(borrowedSample, &description, &bufferBytes)) return false;
    if (videoDescriptionFitsEnvelope(description, d->currentVideoEnvelope())) {
        setAvailabilityFromAnyThread(true);
    }
    if (!d->accepting.load(std::memory_order_acquire) ||
        state() != RecordingState::Recording) {
        return false;
    }
    const quint64 sessionToken = d->acceptingGeneration.load(std::memory_order_acquire);
    if (sessionToken == 0) return false;
    const RecordingVideoResourceEnvelope activeEnvelope = d->activeVideoEnvelope();
    const bool capsOnly = !videoDescriptionFitsEnvelope(description, activeEnvelope);
    qint64 arrival = -1;
    quint64 queueByteCapacity = 0;
    if (!capsOnly) {
        const quint64 perFrameByteLimit = recordingVideoEnvelopeByteLimit(activeEnvelope);
        if (perFrameByteLimit == 0 ||
            perFrameByteLimit > std::numeric_limits<quint64>::max() /
                                    VideoQueueByteBudgetFrames) {
            return false;
        }
        queueByteCapacity = perFrameByteLimit * VideoQueueByteBudgetFrames;
        try {
            arrival = d->hooks.monotonicNanoseconds();
        } catch (...) {
            return false;
        }
        if (arrival < 0) return false;
    }
    {
        std::unique_lock<QMutex> locker(d->queueGate, std::try_to_lock);
        if (!locker.owns_lock()) return false;
        if (!d->accepting.load(std::memory_order_acquire) ||
            state() != RecordingState::Recording ||
            d->acceptingGeneration.load(std::memory_order_acquire) != sessionToken) {
            return false;
        }
        const bool queued = capsOnly
            ? d->videoQueue.tryPushDimensionChange(description, sessionToken)
            : d->videoQueue.tryPushBorrowed(borrowedSample, arrival, bufferBytes,
                                            queueByteCapacity, description);
        if (!queued) return false;
    }
    bool expected = false;
    if (d->drainScheduled.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        try {
            if (d->hooks.drainInvocationScheduled) d->hooks.drainInvocationScheduled();
        } catch (...) {
        }
        QMetaObject::invokeMethod(d->worker, [worker = d->worker] { worker->drain(); },
                                  Qt::QueuedConnection);
    }
    return !capsOnly;
}

bool RecordingController::tryEnqueueAudioSample(GstSample *borrowedSample) noexcept
{
    if (!isAudioSample(borrowedSample) ||
        !d->accepting.load(std::memory_order_acquire) ||
        state() != RecordingState::Recording) {
        return false;
    }
    const quint64 sessionToken = d->acceptingGeneration.load(std::memory_order_acquire);
    if (sessionToken == 0) return false;
    {
        std::unique_lock<QMutex> locker(d->queueGate, std::try_to_lock);
        if (!locker.owns_lock()) return false;
        if (!d->accepting.load(std::memory_order_acquire) ||
            state() != RecordingState::Recording ||
            d->acceptingGeneration.load(std::memory_order_acquire) != sessionToken ||
            !d->audioQueue.tryPushBorrowed(borrowedSample)) {
            return false;
        }
    }
    bool expected = false;
    if (d->drainScheduled.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        try {
            if (d->hooks.drainInvocationScheduled) d->hooks.drainInvocationScheduled();
        } catch (...) {
        }
        QMetaObject::invokeMethod(d->worker, [worker = d->worker] { worker->drain(); },
                                  Qt::QueuedConnection);
    }
    return true;
}

void RecordingController::sessionEnded(bool canFinalize)
{
    setAvailabilityFromAnyThread(false);
    d->closeAcceptance();
    if (state() != RecordingState::Recording) return;
    if (canFinalize) {
        stop();
        return;
    }
    d->state.store(RecordingState::Finalizing, std::memory_order_release);
    emit stateChanged(RecordingState::Finalizing);
    const quint64 generation = d->generation;
    QMetaObject::invokeMethod(d->worker, [worker = d->worker, generation] {
        worker->failUnfinalizable(
            generation,
            QStringLiteral("Mirrored session ended before recording could be finalized"));
    }, Qt::QueuedConnection);
}

void RecordingController::setAvailabilityFromAnyThread(bool newAvailability)
{
    const bool old = d->available.exchange(newAvailability, std::memory_order_acq_rel);
    if (old == newAvailability) return;
    if (QThread::currentThread() == thread()) {
        emit availabilityChanged(newAvailability);
        return;
    }
    QPointer<RecordingController> self(this);
    QMetaObject::invokeMethod(this, [self, newAvailability] {
        if (self && self->available() == newAvailability) {
            emit self->availabilityChanged(newAvailability);
        }
    }, Qt::QueuedConnection);
}

void RecordingController::handleWorkerFinalizing(quint64 generation,
                                                  const QString &)
{
    if (generation != d->generation || state() != RecordingState::Recording) return;
    d->closeAcceptance();
    d->state.store(RecordingState::Finalizing, std::memory_order_release);
    emit stateChanged(RecordingState::Finalizing);
}

void RecordingController::handleWorkerFinished(quint64 generation,
                                                const RecordingResult &result)
{
    if (generation != d->generation || d->cancelled.load(std::memory_order_acquire)) return;
    d->closeAcceptance();
    d->state.store(RecordingState::Idle, std::memory_order_release);
    emit stateChanged(RecordingState::Idle);
    emit finished(result);
}

void RecordingController::handleWorkerFailed(quint64 generation, const QString &error)
{
    if (generation != d->generation || d->cancelled.load(std::memory_order_acquire)) return;
    d->closeAcceptance();
    d->state.store(RecordingState::Idle, std::memory_order_release);
    emit stateChanged(RecordingState::Idle);
    emit failed(error);
}
