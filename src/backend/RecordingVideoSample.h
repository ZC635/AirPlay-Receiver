#pragma once

#include "backend/RecordingTimeline.h"

#include <QString>
#include <QtGlobal>

#include <gst/gst.h>
#include <gst/video/video.h>

#include <algorithm>
#include <limits>

inline constexpr quint64 RecordingVideoBytesPerPixel = 4;
inline constexpr quint64 RecordingVideoMaximumRowPaddingBytes = 256;
inline constexpr quint64 RecordingVideoMaximumBufferTailPaddingBytes = 256;

struct RecordingVideoResourceEnvelope {
    int maximumWidth = 1920;
    int maximumHeight = 1080;
    int maximumFrameRate = 30;
};

struct RecordingVideoBufferLayout {
    int stride = 0;
    gsize frameBytes = 0;
    gsize bufferBytes = 0;
};

inline RecordingVideoResourceEnvelope recordingVideoResourceEnvelope(
    int width, int height, int frameRate) noexcept
{
    return {std::max(width, height), std::min(width, height), frameRate};
}

inline bool recordingVideoResourceEnvelopeIsValid(
    const RecordingVideoResourceEnvelope &envelope) noexcept
{
    return envelope.maximumWidth > 0 && envelope.maximumHeight > 0 &&
           envelope.maximumFrameRate > 0;
}

inline bool recordingVideoDimensionsFitEnvelope(
    int width, int height, const RecordingVideoResourceEnvelope &envelope) noexcept
{
    if (width <= 0 || height <= 0 ||
        !recordingVideoResourceEnvelopeIsValid(envelope)) {
        return false;
    }
    return std::max(width, height) <= envelope.maximumWidth &&
           std::min(width, height) <= envelope.maximumHeight;
}

inline bool recordingVideoFrameRateFitsEnvelope(
    int numerator, int denominator,
    const RecordingVideoResourceEnvelope &envelope) noexcept
{
    if (!recordingVideoResourceEnvelopeIsValid(envelope)) return false;
    if (numerator <= 0 || denominator <= 0) return true;
    return static_cast<quint64>(numerator) <=
           static_cast<quint64>(envelope.maximumFrameRate) *
               static_cast<quint64>(denominator);
}

inline quint64 recordingVideoBufferByteLimit(int width, int height) noexcept
{
    if (width <= 0 || height <= 0) return 0;
    const quint64 rowBytes = static_cast<quint64>(width) *
                             RecordingVideoBytesPerPixel;
    if (rowBytes > std::numeric_limits<quint64>::max() -
                       RecordingVideoMaximumRowPaddingBytes) {
        return 0;
    }
    const quint64 maximumStride = rowBytes + RecordingVideoMaximumRowPaddingBytes;
    const quint64 rows = static_cast<quint64>(height);
    if (maximumStride >
        (std::numeric_limits<quint64>::max() -
         RecordingVideoMaximumBufferTailPaddingBytes) / rows) {
        return 0;
    }
    return maximumStride * rows + RecordingVideoMaximumBufferTailPaddingBytes;
}

inline quint64 recordingVideoEnvelopeByteLimit(
    const RecordingVideoResourceEnvelope &envelope) noexcept
{
    if (!recordingVideoResourceEnvelopeIsValid(envelope)) return 0;
    return std::max(
        recordingVideoBufferByteLimit(envelope.maximumWidth,
                                      envelope.maximumHeight),
        recordingVideoBufferByteLimit(envelope.maximumHeight,
                                      envelope.maximumWidth));
}

inline bool recordingVideoBufferLayout(
    GstBuffer *buffer, int width, int height,
    RecordingVideoBufferLayout *layout, QString *error = nullptr) noexcept
{
    if (!buffer || !layout || width <= 0 || height <= 0) {
        if (error) *error = QStringLiteral("RGBA video buffer or dimensions are invalid");
        return false;
    }

    const quint64 tightStride = static_cast<quint64>(width) *
                                RecordingVideoBytesPerPixel;
    if (tightStride > static_cast<quint64>(std::numeric_limits<int>::max())) {
        if (error) *error = QStringLiteral("RGBA video row exceeds the recording resource envelope");
        return false;
    }

    const GstVideoMeta *meta = gst_buffer_get_video_meta(buffer);
    quint64 offset = 0;
    quint64 stride = tightStride;
    if (meta) {
        if (meta->format != GST_VIDEO_FORMAT_RGBA ||
            meta->width != static_cast<guint>(width) ||
            meta->height != static_cast<guint>(height) || meta->n_planes != 1 ||
            meta->stride[0] <= 0) {
            if (error) *error = QStringLiteral("RGBA video metadata does not match its caps");
            return false;
        }
        offset = meta->offset[0];
        stride = static_cast<quint64>(meta->stride[0]);
    }

    if (stride < tightStride ||
        stride > tightStride + RecordingVideoMaximumRowPaddingBytes) {
        if (error) *error = QStringLiteral("RGBA video stride exceeds the recording resource envelope");
        return false;
    }
    const quint64 rows = static_cast<quint64>(height);
    if (stride > std::numeric_limits<quint64>::max() / rows) {
        if (error) *error = QStringLiteral("RGBA video frame size overflows");
        return false;
    }
    const quint64 frameBytes = stride * rows;
    if (offset > std::numeric_limits<quint64>::max() - frameBytes) {
        if (error) *error = QStringLiteral("RGBA video buffer offset overflows");
        return false;
    }
    const quint64 requiredBytes = offset + frameBytes;
    const quint64 actualBytes = gst_buffer_get_size(buffer);
    const quint64 byteLimit = recordingVideoBufferByteLimit(width, height);
    if (requiredBytes > actualBytes || actualBytes > byteLimit ||
        actualBytes - requiredBytes > RecordingVideoMaximumBufferTailPaddingBytes ||
        frameBytes > G_MAXSIZE) {
        if (error) *error = QStringLiteral("RGBA video buffer exceeds its recording resource envelope");
        return false;
    }

    layout->stride = static_cast<int>(stride);
    layout->frameBytes = static_cast<gsize>(frameBytes);
    layout->bufferBytes = static_cast<gsize>(actualBytes);
    return true;
}
