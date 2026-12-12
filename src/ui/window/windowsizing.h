#pragma once

#include <QList>
#include <QRect>
#include <QMargins>
#include <QtMath>

inline QRect visibleWindowGeometry(QRect requested, const QList<QRect> &screens, QSize minimum)
{
    if (screens.isEmpty()) return requested;
    QRect area = screens.first();
    int best = 0;
    for (const auto &screen : screens) {
        const auto overlap = screen.intersected(requested);
        const int size = overlap.width() * overlap.height();
        if (size > best) {
            best = size;
            area = screen;
        }
    }
    area.setTop(area.top() + qMin(32, area.height() / 10));
    if (!requested.isValid())
        requested = QRect(area.center() - QPoint(minimum.width() / 2, minimum.height() / 2), minimum);
    requested.setSize(requested.size().expandedTo(minimum).boundedTo(area.size().expandedTo(minimum)));
    requested.moveLeft(qBound(area.left(), requested.left(), qMax(area.left(), area.right() - requested.width() + 1)));
    requested.moveTop(qBound(area.top(), requested.top(), qMax(area.top(), area.bottom() - requested.height() + 1)));
    return requested;
}

struct VideoWindowSize {
    QRect client;
    bool docked;
};

inline VideoWindowSize solveVideoWindow(QSize video, double dpr, double scale, QRect workArea, QRect reference,
                                      QMargins frame, QSize minimum, int chromeHeight, int dockWidth, int dockThreshold)
{
    const QSize outerChrome(frame.left() + frame.right(), frame.top() + frame.bottom());
    const QSize available = (workArea.size() - outerChrome).expandedTo(QSize(1, 1));
    const int videoHeight = qMax(1, available.height() - chromeHeight);
    const double requested = scale > 0 ? scale / dpr : qInf();
    const auto fittingScale = [&](int sideWidth) {
        return qMin(double(qMax(1, available.width() - sideWidth)) / video.width(), double(videoHeight) / video.height());
    };
    const auto widthAt = [&](int sideWidth) { return qRound(video.width() * qMin(requested, fittingScale(sideWidth))); };
    const bool docked = dockWidth > 0 && available.width() >= dockThreshold
        && widthAt(dockWidth) + dockWidth >= dockThreshold;
    const int side = docked ? dockWidth : 0;
    const double actual = qMin(requested, fittingScale(side));
    const QSize desired(qRound(video.width() * actual) + side, qRound(video.height() * actual) + chromeHeight);
    const QSize clientSize = desired.expandedTo(minimum).boundedTo(available).expandedTo(QSize(1, 1));
    const QSize frameSize = clientSize + outerChrome;
    const QPoint ideal = reference.topLeft()
        + QPoint(reference.width() / 2 - frameSize.width() / 2,
                 reference.height() / 2 - frameSize.height() / 2);
    const QPoint outer(qBound(workArea.left(), ideal.x(), qMax(workArea.left(), workArea.right() - frameSize.width() + 1)),
                       qBound(workArea.top(), ideal.y(), qMax(workArea.top(), workArea.bottom() - frameSize.height() + 1)));
    return {QRect(outer + QPoint(frame.left(), frame.top()), clientSize), docked};
}
