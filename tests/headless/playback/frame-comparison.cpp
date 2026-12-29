#include "checks.h"
#include "capture/framecomparison.h"
#include "ui/window/referenceoverlay.h"

#include <QPainter>

class ComparisonProbe
{
public:
    static void checkDivider(qreal ratio, int height, int column, bool clipped)
    {
        const auto line = (column + .5) / ratio;
        const auto outline = clipped ? QColor(15, 130, 234) : QColor(Qt::white);
        QImage original(QSize(30, height + 4) * ratio, QImage::Format_ARGB32_Premultiplied);
        original.setDevicePixelRatio(ratio);
        original.fill(clipped ? QColor(20, 30, 50, 127) : QColor(60, 52, 150));
        auto actual = original.copy();
        QPainter before(&original), after(&actual);
        for (auto *p : {&before, &after}) {
            p->translate(1, 2);
            if (clipped) p->setClipRect(1, 0, 24, height / 2 + 1);
        }

        // Original full-height stroke and a single rounded rectangle.
        before.fillRect(QRectF(line - 1.5, 0, 3, height), QColor(0, 0, 0, 150));
        before.fillRect(QRectF(line - .5 / ratio, 0, 1 / ratio, height), Qt::white);
        before.setRenderHint(QPainter::Antialiasing);
        before.translate(13., height / 2.);
        before.setPen(QPen(outline, 1.5));
        before.setBrush(QColor(22, 26, 32, 230));
        before.drawRoundedRect(QRectF(-11.5, -16, 23, 32), 8, 8);
        before.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (int sign : {-1, 1})
            before.drawPolyline(QPolygonF{{3. * sign, -3}, {6. * sign, 0}, {3. * sign, 3}});
        before.end();
        ReferenceOverlay::drawDivider(after, line, QSize(26, height), ratio, outline);
        after.end();
        check(actual == original, "comparison divider must match unsegmented painting pixel for pixel");
    }
};

void runChecks(const QDir &)
{
    using namespace FrameComparison;
    for (const int width : {1, 1000, 1001}) {
        QImage a(width, 7, QImage::Format_ARGB32), b(width, 7, QImage::Format_RGBA8888);
        for (int y = 0; y < a.height(); ++y) {
            for (int x = 0; x < width; ++x) {
                a.setPixel(x, y, qRgba(x % 256, y, 0, 153));
                b.setPixel(x, y, qRgba(x % 256, y, 255, 241));
            }
        }
        a.setDevicePixelRatio(1.25);
        b.setDevicePixelRatio(1.25);
        const auto originalA = a.copy(), originalB = b.copy();
        check(columnAt(-.1, width) == 0 && columnAt(1.2, width) == width
            && columnAt(.5, width) == (width + 1) / 2, "clamp and round half up");
        for (int k : {-1, 0, 1, width / 4, (width + 1) / 2, width - 1, width, width + 1}) {
            const auto image = compose(a, b, k);
            bool exact = image.size() == a.size() && image.devicePixelRatio() == 1.25;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < width; ++x)
                    exact &= image.pixel(x, y) == (x < k ? a : b).pixel(x, y);
            check(exact && a == originalA && b == originalB, "preserve the original RGBA columns on both sides");
        }
        check(compose({}, b, width).isNull() && compose(a, b.copy(0, 0, width, 3), 0).isNull(),
              "reject missing and mismatched images even at the endpoints");
    }
    check(columnAt(.25, 1000) == 250 && columnAt(.5, 1001) == 501 && columnAt(.75, 1001) == 751,
          "known physical boundaries");

    for (const auto ratio : {1., 1.25, 1.5, 1.75, 2., 2.25, 2.5, 3., 4.}) {
        const int width = qRound(26 * ratio);
        for (int height : {17, 541})
            for (int column : {0, width / 2, width - 1})
                for (bool clipped : {false, true})
                    ComparisonProbe::checkDivider(ratio, height, column, clipped);
    }
}
