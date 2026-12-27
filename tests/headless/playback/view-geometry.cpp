#include "checks.h"
#include "video/viewgeometry.h"
#include "ui/window/windowsizing.h"

namespace {
void actualPixels()
{
    ViewGeometry view;
    const QSize uhd(3840, 2160), hd(1920, 1080);
    check(!view.actualPixels(hd, uhd), "no actual pixels before video");
    view.setSizes({960, 540}, uhd);
    check(!view.actualPixels({}, uhd) && !view.actualPixels(hd, {}),
          "no actual pixels for an empty viewport or absent texture");
    const auto verify = [&](QSize logical, QSize display, QSize viewport, QSize texture, double zoom,
                            QSize expected, bool reduced = false, bool limited = false) {
        view.setSizes(logical, display);
        const auto result = view.actualPixels(viewport, texture);
        check(result && qFuzzyCompare(result->scale, zoom) && result->reduced == reduced
              && result->limited == limited, "match the requested detail or report its limiting factor");
        view.setFocus(result->scale, {.75, .5});
        const auto rect = view.pictureBounds(viewport);
        check(rect.size() == expected, "project the entire picture before clipping");
        view.setFocus(view.actualPixels(viewport, texture)->scale, view.focus());
        check(view.pictureBounds(viewport) == rect, "no rounding drift after applying the same scale");
    };
    const QSize logical(960, 540);
    for (double dpr : {1., 1.25, 1.5, 2.})
        verify(logical, uhd, logical * dpr, uhd, 4 / dpr, uhd);
    check(view.pictureBounds(hd).topLeft() == QPoint(-1920, -540), "off-center 4K detail at 200 percent");
    verify({801, 501}, uhd, {1001, 626}, uhd, 3840. / 1001, uhd);
    for (int angle : {0, 90, 180, 270}) {
        const bool portrait = angle % 180;
        const auto display = portrait ? uhd.transposed() : uhd;
        verify(logical, display, hd, display, portrait ? 32. / 9 : 2, display);
        const auto focus = ViewGeometry::rotatedFocus({.75, .5}, angle);
        view.setFocus(view.scale(), focus);
        check(view.pictureBounds(hd).topLeft() == QPoint(960 - focus.x() * display.width(),
              540 - focus.y() * display.height()), "use the corrected display orientation exactly once");
    }
    // 720 x 540, SAR 4:3, with and without a quarter turn.
    verify(logical, logical, {1280, 720}, logical, .75, logical);
    verify(logical, {540, 960}, {1280, 720}, {540, 960}, 4. / 3, {540, 960});
    verify(logical, uhd, hd, hd, 1, hd, true);
    verify({320, 180}, uhd, {320, 180}, uhd, 8, {2560, 1440}, false, true);
    verify(logical, {96, 54}, hd, {96, 54}, .1, {192, 108}, false, true);
}

void selectionBounds()
{
    ViewGeometry view;
    check(!view.zoomToSelection({0, 0, 200, 100}), "no selection without video");
    view.setSizes({800, 500}, {1920, 1080});
    const QRectF center(200, 125, 400, 250);
    for (const auto &drag : {center, QRectF(center.bottomRight(), center.topLeft()),
                             QRectF(center.bottomLeft(), center.topRight()), QRectF(center.topRight(), center.bottomLeft())}) {
        view.reset();
        check(view.zoomToSelection(drag) && view.scale() == 2 && view.focus() == QPointF(.5, .5)
            && view.visibleAreaAtFit() == center, "all four corners produce a reversible centered 2x view");
    }
    view.reset();
    check(!view.zoomToSelection({0, 0, 800, 25}) && !view.zoomToSelection({0, 480, 800, 20})
        && !view.zoomToSelection({0, 0, 800, 27}), "reject letterbox and accidental slivers");
    check(view.zoomToSelection({200, -45, 200, 195}) && view.scale() == 4
        && view.focus() == QPointF(.375, 62.5 / 450), "only picture pixels determine scale and center");
    check(view.zoomToSelection({390, 240, 20, 20}) && view.scale() == 8,
          "tiny detail stops at the maximum scale");
    const auto focus = view.focus();
    check(view.zoomToSelection({190, 330, 20, 20}) && view.scale() == 8
        && view.focus() == focus + QPointF(-200.0 / 6400, 90.0 / 3600), "recenter even at the scale limit");
    check(view.clippedSelection({-20, -10, 850, 550}) == QRectF(0, 0, 800, 500), "clip outside the widget too");
    view.setFocus(.1, {.5, .5});
    check(view.zoomToSelection({0, 0, 800, 500}) && view.scale() == 1 && view.focus() == QPointF(.5, .5),
          "a small visible frame can be selected in its entirety");
    view.setSizes({800, 500}, {1080, 1920});
    check(view.zoomToSelection({-100, 100, 500, 250}) && view.scale() == 2 && view.focus() == QPointF(.25, .45),
          "preserve the fractional width of a rotated portrait");
}

void fullViewBounds()
{
    ViewGeometry view;
    check(view.visibleAreaAtFit().isEmpty(), "no outline without a valid picture");
    view.setSizes({800, 500}, {1920, 1080});
    check(view.visibleAreaAtFit().isEmpty(), "a fitted landscape picture has no outline");
    view.setFocus(2, {.5, .5});
    check(view.visibleAreaAtFit() == QRectF(200, 125, 400, 250), "whole viewport projects into the fit picture");
    view.setFocus(1, {.5, .5});
    view.moveTo({100, 0});
    check(view.visibleAreaAtFit() == QRectF(0, 25, 700, 450), "exclude both letterbox and exposed margin");
    view.setFocus(.1, {.5, .5});
    check(view.visibleAreaAtFit().isEmpty(), "no outline when zoomed out and entirely visible");
    view.moveTo({1e5, 1e5});
    check(view.visibleAreaAtFit() == QRectF(0, 25, 160, 160), "small picture clipped at two edges");
    view.setFocus(8, {.5, .5});
    view.moveTo({-1e5, -1e5});
    check(view.visibleAreaAtFit() == QRectF(798, 473, 2, 2), "two-pixel corner at maximum zoom");

    view.setSizes({800, 500}, {1080, 1920});
    view.setFocus(2, {.5, .5});
    check(view.visibleAreaAtFit() == QRectF(259.375, 125, 281.25, 250), "rotated portrait spans only the visible width");
    view.setSizes({1600, 1000}, {1080, 1920});
    check(view.visibleAreaAtFit() == QRectF(518.75, 250, 562.5, 500), "resizing preserves fractional coordinates");

    view.setSizes({1070, 129}, {25, 7838});
    view.setFocus(.1, {.5, .5});
    check(view.visibleAreaAtFit().isEmpty(), "a subpixel-wide picture entirely within the window needs no outline");
    view.moveTo({1070, 50});
    check(!view.visibleAreaAtFit().isEmpty(), "the same narrow picture is outlined when partly outside");
}

void navigationBounds()
{
    ViewGeometry view;
    const QRectF area(0, 0, 200, 125);
    const auto near = [](QPointF a, QPointF b) {
        return std::abs(a.x() - b.x()) < 1e-9 && std::abs(a.y() - b.y()) < 1e-9;
    };
    const auto matches = [&](QRectF a, QRectF b) {
        return near(a.topLeft(), b.topLeft()) && near(a.bottomRight(), b.bottomRight());
    };
    const auto drag = [&](QPointF delta) { view.moveTo(view.topLeft() + view.navigationPan(area, delta)); };
    check(view.navigationPicture(area).isEmpty() && view.navigationOutline(area).isEmpty()
        && !view.navigationFocus(area, {}) && view.navigationPan(area, {1, 1}).isNull(), "no navigation before video");
    view.setSizes({800, 500}, {1920, 1080});
    check(matches(view.navigationPicture(area), {0, 6.25, 200, 112.5}) && view.navigationOutline(area).isEmpty()
        && view.navigationFocus(area, {160, 62.5}) == QPointF(.8, .5), "fit has no box but supports point navigation");
    check(view.zoomToSelection({200, 125, 400, 250}) && near(view.topLeft(), {-400, -200})
        && matches(view.navigationOutline(area), {50, 31.25, 100, 62.5}), "selected center projected into letterboxed map");
    drag({25, 0});
    check(near(view.focus(), {.625, .5}) && near(view.topLeft(), {-600, -200})
        && matches(view.navigationOutline(area), {75, 31.25, 100, 62.5}), "moving the box right pans the picture left");
    view.setFocus(2, *view.navigationFocus(area, {160, 62.5}));
    check(!view.navigationFocus(area, {160, 2}) && !view.navigationFocus({}, {0, 0})
        && near(view.topLeft(), {-880, -200}) && matches(view.navigationOutline(area), {110, 31.25, 90, 62.5}),
        "ignore black bars and project the actual intersection");
    drag({});
    check(near(view.focus(), {.8, .5}), "a stationary press inside a clipped box never adopts the box center");
    drag({-5, 2.25});
    check(near(view.focus(), {.775, .52}), "off-center grab retains its offset in both axes");
    view.setFocus(8, {.5, .5});
    drag({1e6, 1e6});
    check(view.focus().x() > 1 && view.focus().y() > 1
        && matches(view.navigationOutline(area), {199.5, 118.25, .5, .5}), "half-pixel corner when focus is outside");
    drag({-1, -1});
    check(matches(view.navigationOutline(area), {198.5, 117.25, 1.5, 1.5}), "reverse as soon as the pointer moves back");
    view.setFocus(.1, {.5, .5});
    check(view.navigationOutline(area).isEmpty(), "all pixels visible below fit");
    drag({-1e6, -1e6});
    check(matches(view.navigationOutline(area), {0, 6.25, 40, 40}), "small picture partly outside the top left");

    const auto offset = area.translated(12.5, 3.25);
    view.setSizes({800, 500}, {1080, 1920});
    const auto rotated = ViewGeometry::rotatedFocus({.8, .5}, 90);
    view.setFocus(2, rotated);
    check(near(rotated, {.5, .8}) && matches(view.navigationPicture(offset), {77.34375, 3.25, 70.3125, 125})
        && matches(view.navigationOutline(offset), {77.34375, 72, 70.3125, 56.25})
        && !view.navigationFocus(offset, {12.5, 54}), "portrait projection excludes side bars in an inset map");
    for (const auto angle : {0, 90, 180, 270}) {
        const auto point = ViewGeometry::rotatedFocus({1.1, -.2}, angle);
        check(near(ViewGeometry::rotatedFocus(point, -angle), {1.1, -.2}), "rotation round trip outside the picture");
    }
    // 720 x 576 with sample aspect ratio 16:15 is displayed as 768 x 576.
    view.setSizes({800, 500}, {768, 576});
    view.setFocus(1, {.5, .5});
    check(matches(view.navigationPicture(area), {100.0 / 6, 0, 1000.0 / 6, 125})
        && near(view.navigationFocus(area, {50, 62.5}).value(), {.2, .5}), "non-square pixels use the display aspect");
    view.setSizes({1070, 129}, {25, 7838});
    view.setFocus(1, {.5, .5});
    check(view.navigationOutline(area).isEmpty(), "subpixel fit remains unmarked");
    view.moveTo({1070, 50});
    const auto strip = view.navigationOutline(area);
    check(strip.width() > 0 && strip.width() < .2 && near(strip.topLeft(), view.navigationPicture(area).topLeft()),
          "the thinnest visible strip retains fractional precision");
}

void restoredPixelEdges()
{
    ViewGeometry view;
    check(view.pictureBounds({1000, 625}).isEmpty(), "no physical picture without a viewport");
    view.setSizes({800, 500}, {1920, 1080});
    view.setFocus(3, {.5, .5});
    view.moveTo({-801, -444});
    const auto crop = view.pictureBounds({1000, 625});
    const auto focus = view.focus();
    view.reset();
    view.setFocus(3, focus);
    check(crop == QRect(-1001, -555, 3000, 1688) && view.pictureBounds({1000, 625}) == crop,
          "a 125% half-pixel edge survives full preview and restore");
    view.moveTo({-801, -444.000001});
    check(view.pictureBounds({1000, 625}).height() == 1687, "a real move past the rounding boundary still counts");

    view.reset();
    view.moveTo({-114, 161});
    const auto rotated = view.pictureBounds({1200, 750});
    const QPointF opposite(1, 1);
    const auto original = opposite - view.focus();
    view.reset();
    view.setFocus(1, opposite - original);
    check(rotated.top() == 242 && view.pictureBounds({1200, 750}) == rotated,
          "a 150% half-pixel edge survives the 180-degree focus conversion");
}
}

void runChecks(const QDir &)
{
    actualPixels();
    selectionBounds();
    fullViewBounds();
    navigationBounds();
    restoredPixelEdges();
    ViewGeometry geometry;
    geometry.setSizes({800, 500}, {1920, 1080});
    check(geometry.canPanBy({1, 0}) && geometry.canPanBy({0, -1}), "both axes can pan at fit");
    geometry.moveTo({60, -15});
    check(geometry.topLeft() == QPointF(60, -15), "a fitted picture can move into and past the letterbox");
    geometry.reset();

    const QPointF anchor(300, 260);
    const QPointF original = (anchor - geometry.topLeft()) / geometry.frameSize().width();
    geometry.zoomAt(anchor, .5);
    check(geometry.frameSize() == QSizeF(400, 225) && geometry.topLeft() == QPointF(150, 142.5),
          "zooming out of fit keeps the point under the pointer");
    geometry.zoomAt(anchor, 2);
    const QPointF enlarged = (anchor - geometry.topLeft()) / geometry.frameSize().width();
    check((original - enlarged).manhattanLength() < .000001, "off-center anchor remains fixed through 1x");

    geometry.moveTo({40, 70});
    check(geometry.topLeft() == QPointF(40, 70), "an enlarged picture can expose margins on both axes");
    geometry.moveTo({-100000, -100000});
    const auto corner = geometry.topLeft();
    check(corner.x() + geometry.frameSize().width() > 0 && corner.y() + geometry.frameSize().height() > 0
          && !geometry.canPanBy({-1, 0}) && !geometry.canPanBy({0, -1}) && geometry.canPanBy({1, 1}),
          "extreme pans keep part of the picture visible and allow reversing");
    geometry.zoomAt(anchor, 100);
    check(geometry.scale() == 8, "zoom is capped at 8x");

    geometry.setFocus(.5, {.5, .5});
    geometry.moveTo({30, 15});
    check(geometry.topLeft() == QPointF(30, 15) && geometry.focus().y() > 1,
          "a reduced picture can move entirely away from the viewport center");
    const auto focus = geometry.focus();
    geometry.setSizes({1600, 1000}, {1920, 1080});
    check(geometry.topLeft() == QPointF(60, 30) && geometry.focus() == focus,
          "resize preserves the off-center framing below fit");
    geometry.zoomAt({0, 0}, 0);
    check(geometry.scale() == .1 && geometry.topLeft() == QPointF(60, 30),
          "zooming over empty space uses the nearest picture edge down to 0.1x");
    geometry.moveTo({100000, 100000});
    check(geometry.topLeft().x() < 1600 && geometry.topLeft().y() < 1000
          && !geometry.canPanBy({1, 0}) && !geometry.canPanBy({0, 1}) && geometry.canPanBy({-1, -1}),
          "the smallest picture cannot disappear past the bottom right");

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
