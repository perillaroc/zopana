#include "checks.h"
#include "video/viewgeometry.h"
#include "ui/window/windowsizing.h"

void runChecks(const QDir &)
{
    ViewGeometry geometry;
    geometry.setSizes({800, 500}, {1920, 1080});
    const QPointF anchor(300, 260);
    const QPointF original = (anchor - geometry.topLeft()) / geometry.frameSize().width();
    geometry.zoomAt(anchor, 2);
    const QPointF enlarged = (anchor - geometry.topLeft()) / geometry.frameSize().width();
    check((original - enlarged).manhattanLength() < .000001, "off-center anchor remains fixed through zoom");

    geometry.moveTo({-100000, -100000});
    check(geometry.topLeft() == QPointF(-800, -400), "pan clamps to both frame edges");
    geometry.zoomAt(anchor, 100);
    check(geometry.scale() == 8, "zoom is capped at 8x");

    geometry.setSizes({800, 500}, {720, 1280});
    geometry.reset();
    check(geometry.scale() == 1 && geometry.frameSize() == QSizeF(281.25, 500)
          && geometry.topLeft() == QPointF(259.375, 0), "rotated display fits centered with letterbox");

    const QMargins margins(6, 7, 8, 9);
    for (const QRect work : {QRect(0, 0, 3200, 1600), QRect(-3200, -1600, 3200, 1600)}) {
        const auto frameAt = [&](double scale, const QRect &reference) {
            return solveVideoWindow({1920, 1080}, 2, scale, work, reference, margins, {640, 400},
                111, 0, 900).client.marginsAdded(margins);
        };
        const QRect initial = frameAt(1, QRect(work.topLeft() + QPoint(900, 350), QSize(960, 650)));
        check(frameAt(1, initial) == initial, "reapplying the same size keeps the outer window position");
        QRect frame = initial;
        for (const double scale : {.5, 1., 1.5, 2., 1.}) frame = frameAt(scale, frame);
        check(frame == initial, "cycling window sizes returns to the original frame");
    }

    const auto smallWindow = solveVideoWindow({3840,2160},1.5,2,QRect(4000,80,880,620),QRect(5200,0,700,500),
        QMargins(8,8,8,8),QSize(640,400),130,325,900);
    check(!smallWindow.docked && QRect(4000,80,880,620).contains(smallWindow.client.marginsAdded(QMargins(8,8,8,8))),
        "small secondary work area clamps a 4K request and selects an overlay");
    const auto large = solveVideoWindow({3840,2160},2,0,QRect(0,0,1920,1040),QRect(100,100,1100,720),
        {},QSize(640,400),130,325,900);
    check(large.docked && QRect(0,0,1920,1040).contains(large.client), "fit includes the dock where the 4K sample can support it");

    const QList<QRect> screens{QRect(0, 0, 1920, 1040), QRect(-1600, 0, 1600, 900)};
    const auto left = visibleWindowGeometry(QRect(-1500, 120, 900, 600), screens, {640, 400});
    check(left.left() < 0 && screens[1].contains(left), "negative-coordinate display stays on its screen");
    const auto removed = visibleWindowGeometry(QRect(6000, -3000, 4000, 3000), {screens[0]}, {640, 400});
    check(screens[0].contains(removed) && removed.top() >= 32, "removed screen and oversized window clamp visibly");
    const auto missing = visibleWindowGeometry({}, screens, {640, 400});
    check(missing.isValid() && screens[0].contains(missing), "invalid geometry receives visible default");
}
