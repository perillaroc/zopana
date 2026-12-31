#pragma once

#include <QPointF>
#include <QRectF>
#include <QSizeF>

#include <algorithm>
#include <cmath>
#include <optional>

// Coordinates are logical pixels within the video widget, including letterboxing.
class ViewGeometry
{
public:
    static constexpr double minScale = 0.1, maxScale = 8.0;
    static double clampScale(double scale)
    {
        // Inverse wheel steps can land a rounding error away from fit.
        return qFuzzyCompare(scale, 1.0) ? 1.0 : std::clamp(scale, minScale, maxScale);
    }

    bool valid() const { return !viewport_.isEmpty() && !display_.isEmpty(); }
    bool operator==(const ViewGeometry &) const = default;
    double scale() const { return scale_; }
    QPointF focus() const { return focus_; }
    QPointF topLeft() const { return topLeft_; }

    struct PixelTarget {
        double scale;
        bool reduced;
        bool limited;
    };

    std::optional<PixelTarget> actualPixels(QSize pixels, QSize texture) const
    {
        if (!valid() || pixels.isEmpty() || texture.isEmpty()) return std::nullopt;
        const double detail = std::min({1.0, texture.width() / display_.width(),
                                        texture.height() / display_.height()});
        const double requested = detail / fitRatio(pixels);
        const double scale = clampScale(requested);
        return PixelTarget{scale, detail < 1, !qFuzzyCompare(scale, requested)};
    }

    QRect pictureBounds(QSize pixels) const
    {
        if (!valid() || pixels.isEmpty()) return {};
        // Fractional DPR rounds the two framebuffer dimensions independently.
        // Fit once in physical pixels to avoid stretching a native-size picture.
        const auto frame = display_ * (fitRatio(pixels) * scale_);
        const double dx = pixels.width() / viewport_.width();
        const double dy = pixels.height() / viewport_.height();
        const auto origin = constrainedOrigin(
            {pixels.width() / 2.0 - focus_.x() * frame.width(), pixels.height() / 2.0 - focus_.y() * frame.height()},
            pixels, frame, {16 * dx, 16 * dy});
        const auto pixelEdge = [](double edge) {
            // A round trip through normalized focus can put an exact half-pixel
            // on either side of the tie. Keep qRound's tie rule in both cases.
            const double half = std::floor(edge) + .5;
            return qRound(std::abs(edge - half) < 1e-8 ? half : edge);
        };
        const int left = pixelEdge(origin.x());
        const int top = pixelEdge(origin.y());
        // Opposite half-pixel ties across zero must not add a column or row.
        const auto extent = [&](double start, double length, int edge) {
            if (qFuzzyCompare(length, double(qRound(length)))) return qRound(length);
            return pixelEdge(start + length) - edge;
        };
        return {left, top, extent(origin.x(), frame.width(), left), extent(origin.y(), frame.height(), top)};
    }

    QSizeF frameSize() const
    {
        if (!valid())
            return {0, 0};
        return display_ * (fitRatio(viewport_) * scale_);
    }

    void setSizes(QSizeF viewport, QSizeF display)
    {
        viewport_ = viewport;
        display_ = display;
        placeAtFocus();
    }

    static QPointF rotatedFocus(QPointF point, int degrees)
    {
        switch ((degrees % 360 + 360) % 360) {
        case 90: return {1 - point.y(), point.x()};
        case 180: return {1 - point.x(), 1 - point.y()};
        case 270: return {point.y(), 1 - point.x()};
        default: return point;
        }
    }

    // Display size already accounts for rotation and the pixel aspect ratio.
    QRectF navigationPicture(QRectF area) const
    {
        if (!valid() || area.isEmpty()) return {};
        const auto size = display_.scaled(area.size(), Qt::KeepAspectRatio);
        return {area.center() - QPointF(size.width(), size.height()) / 2, size};
    }

    QRectF navigationOutline(QRectF area) const
    {
        const auto map = navigationPicture(area);
        if (map.isEmpty()) return {};
        const QRectF viewport(QPointF{}, viewport_);
        const QRectF picture(topLeft_, frameSize());
        const auto visible = viewport.intersected(picture);
        // Compare the corners. Subtracting large offsets to recover the width
        // of a very narrow picture can change its size by a rounding error.
        if (visible.isEmpty() || qFuzzyCompare(visible, picture)) return {};
        const auto ratio = map.width() / picture.width();
        return {map.topLeft() + (visible.topLeft() - topLeft_) * ratio, visible.size() * ratio};
    }

    QRectF visibleAreaAtFit() const
    {
        return navigationOutline({QPointF{}, viewport_});
    }

    std::optional<QPointF> navigationFocus(QRectF area, QPointF point) const
    {
        const auto map = navigationPicture(area);
        if (map.isEmpty() || !map.contains(point)) return std::nullopt;
        return QPointF((point.x() - map.left()) / map.width(), (point.y() - map.top()) / map.height());
    }

    // The clipped outline need not be centered on the focus. Apply each pointer
    // delta to the existing picture origin, consuming overshoot at a pan limit.
    QPointF navigationPan(QRectF area, QPointF delta) const
    {
        const auto map = navigationPicture(area);
        if (map.isEmpty()) return {};
        return -delta * (frameSize().width() / map.width());
    }

    QRectF clippedSelection(QRectF drag) const
    {
        if (!valid()) return {};
        return drag.normalized().intersected(QRectF(QPointF{}, viewport_))
            .intersected(QRectF(topLeft_, frameSize()));
    }

    bool zoomToSelection(QRectF drag)
    {
        const auto area = clippedSelection(drag);
        // Reject accidental slivers, including drags mostly in the letterbox.
        constexpr double minimumEdge = 4;
        if (area.width() < minimumEdge || area.height() < minimumEdge) return false;
        const auto center = area.center() - topLeft_;
        const auto frame = frameSize();
        const double factor = std::min(viewport_.width() / area.width(), viewport_.height() / area.height());
        setFocus(scale_ * factor, {center.x() / frame.width(), center.y() / frame.height()});
        return true;
    }

    void setFocus(double scale, QPointF focus)
    {
        scale_ = clampScale(scale);
        focus_ = focus;
        placeAtFocus();
    }

    void reset()
    {
        setFocus(1, {0.5, 0.5});
    }

    void zoomAt(QPointF pointer, double newScale)
    {
        newScale = clampScale(newScale);
        if (!valid() || newScale == scale_)
            return;
        const auto frame = frameSize();
        const QPointF anchor(std::clamp(pointer.x(), std::max(0.0, topLeft_.x()),
                                        std::min(viewport_.width(), topLeft_.x() + frame.width())),
                             std::clamp(pointer.y(), std::max(0.0, topLeft_.y()),
                                        std::min(viewport_.height(), topLeft_.y() + frame.height())));
        const double previous = scale_;
        scale_ = newScale;
        moveTo(anchor + (scale_ / previous) * (topLeft_ - anchor));
    }

    void moveTo(QPointF position)
    {
        if (!valid())
            return;
        topLeft_ = constrainedOrigin(position);
        const auto frame = frameSize();
        focus_ = {(viewport_.width() / 2 - topLeft_.x()) / frame.width(),
                  (viewport_.height() / 2 - topLeft_.y()) / frame.height()};
    }

    bool canPanBy(QPointF delta) const
    {
        return valid() && constrainedOrigin(topLeft_ + delta) != topLeft_;
    }

private:
    double fitRatio(QSizeF viewport) const
    {
        return std::min(viewport.width() / display_.width(), viewport.height() / display_.height());
    }

    QPointF constrainedOrigin(QPointF position) const
    {
        return constrainedOrigin(position, viewport_, frameSize(), {16, 16});
    }

    static QPointF constrainedOrigin(QPointF position, QSizeF viewport, QSizeF frame, QSizeF strip)
    {
        auto limit = [](double origin, double viewport, double length, double strip) {
            // Leave a visible strip to grab, even when the picture fits on this axis.
            const double visible = std::min({strip, viewport / 2, length / 2});
            return std::clamp(origin, visible - length, viewport - visible);
        };
        return {limit(position.x(), viewport.width(), frame.width(), strip.width()),
                limit(position.y(), viewport.height(), frame.height(), strip.height())};
    }

    void placeAtFocus()
    {
        // The viewport center can lie outside the picture. Preserve that
        // focus across layout changes even when a visibility limit applies.
        if (!valid()) {
            topLeft_ = {};
            return;
        }
        const auto frame = frameSize();
        topLeft_ = constrainedOrigin({viewport_.width() / 2 - focus_.x() * frame.width(),
                                      viewport_.height() / 2 - focus_.y() * frame.height()});
    }

    QSizeF viewport_;
    QSizeF display_;
    double scale_ = 1;
    QPointF focus_{0.5, 0.5};
    QPointF topLeft_;
};
