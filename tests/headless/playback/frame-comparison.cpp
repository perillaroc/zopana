#include "checks.h"
#include "capture/framecomparison.h"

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
}
