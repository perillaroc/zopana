#pragma once

#include <QImage>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace FrameComparison {
// A column is a boundary between pixels. Both endpoints are valid.
inline int columnAt(double fraction, int width)
{
    if (width <= 0 || !std::isfinite(fraction)) return 0;
    return qRound(std::clamp(fraction, 0., 1.) * width);
}

// Export only. Interactive drawing clips the pinned image over the video.
inline QImage compose(const QImage &reference, QImage current, int column)
{
    if (current.isNull() || reference.size() != current.size()) return {};
    if (column <= 0) return current;
    if (column >= current.width()) return reference;
    const auto left = reference.convertToFormat(QImage::Format_ARGB32);
    current = std::move(current).convertToFormat(QImage::Format_ARGB32);
    if (left.isNull() || current.isNull() || !current.bits()) return {};
    for (int y = 0; y < current.height(); ++y)
        std::memcpy(current.scanLine(y), left.constScanLine(y), size_t(column) * sizeof(QRgb));
    return current;
}
}
