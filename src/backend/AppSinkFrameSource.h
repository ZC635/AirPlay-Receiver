#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>
#include <functional>
#include <optional>

namespace VideoFrameLimits {
// The receiver advertises at most 1080p; these caps also admit UHD RGBA while
// bounding each application-owned copy of an attacker-controlled frame.
inline constexpr int MaxDimension = 4096;
inline constexpr qsizetype MaxBytes = 32 * 1024 * 1024;

inline bool dimensionsAreValid(int width, int height) {
    return width > 0 && height > 0 &&
           width <= MaxDimension && height <= MaxDimension;
}

inline std::optional<qsizetype> checkedByteCount(int width, int height,
                                                 int bytesPerLine) {
    if (!dimensionsAreValid(width, height) || bytesPerLine <= 0) {
        return std::nullopt;
    }

    const qint64 minimumBytesPerLine = static_cast<qint64>(width) * 4;
    if (static_cast<qint64>(bytesPerLine) < minimumBytesPerLine) {
        return std::nullopt;
    }

    const qint64 byteCount = static_cast<qint64>(bytesPerLine) * height;
    if (byteCount <= 0 || byteCount > MaxBytes) {
        return std::nullopt;
    }
    return static_cast<qsizetype>(byteCount);
}
}

struct VideoFrameSample {
    QByteArray bytes;
    int width = 0;
    int height = 0;
    int bytesPerLine = 0;
    QString format;
};

class AppSinkFrameSource {
public:
    virtual ~AppSinkFrameSource() = default;
    virtual std::optional<VideoFrameSample> pullSample() = 0;
    virtual void setFrameAvailableCallback(std::function<void()> callback) = 0;
    virtual void start() {}
};
