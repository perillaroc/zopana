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

inline bool isOpaquePremultipliedArgb32(const QImage &image)
{
    if (image.format() != QImage::Format_ARGB32_Premultiplied) return false;
    const int width = image.width();
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        QRgb mask = 0xff000000;
        for (int x = 0; x < width; ++x) mask &= row[x];
        if (qAlpha(mask) != 255) return false;
    }
    return true;
}

// Export only. Interactive drawing clips the pinned image over the video.
inline QImage compose(const QImage &reference, QImage current, int column)
{
    if (current.isNull() || reference.size() != current.size()) return {};
    if (column <= 0) return current;
    if (column >= current.width()) return reference;
    // Join matching framebuffer formats before converting the exported pixels.
    const auto native = current.format();
    const bool match = reference.format() == native
        && (native == QImage::Format_ARGB32_Premultiplied || native == QImage::Format_RGB32);
    const auto format = match ? native : QImage::Format_ARGB32;
    const auto left = reference.convertToFormat(format);
    current = std::move(current).convertToFormat(format);
    if (left.isNull() || current.isNull() || !current.bits()) return {};
    for (int y = 0; y < current.height(); ++y)
        std::memcpy(current.scanLine(y), left.constScanLine(y), size_t(column) * sizeof(QRgb));
    // Opaque pixels have identical straight and premultiplied ARGB bytes.
    if (isOpaquePremultipliedArgb32(current)) {
        if (!current.reinterpretAsFormat(QImage::Format_ARGB32)) return {};
        return current;
    }
    return std::move(current).convertToFormat(QImage::Format_ARGB32);
}
}
