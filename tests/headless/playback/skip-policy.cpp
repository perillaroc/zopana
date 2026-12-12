#include "checks.h"
#include "playback/skippolicy.h"
#include <limits>

void runChecks(const QDir &)
{
    SkipPolicy bounds{10, 15};
    const auto waiting = bounds.updateBounds(std::numeric_limits<double>::quiet_NaN(), true, 0);
    const auto unseekable = bounds.updateBounds(120, false, 0);
    check(waiting == SkipPolicy::Bounds::Waiting && unseekable == SkipPolicy::Bounds::Waiting && !bounds.inOutro(119),
        "unknown duration and unseekable media have no outro boundary");
    check(bounds.updateBounds(120, true, 25) == SkipPolicy::Bounds::Ready && bounds.crossedOutro(104, 107),
        "late bounds inside the body handle a multi-second crossing without moving the playback start");
    SkipPolicy late{10, 15};
    check(late.updateBounds(120, true, 106) == SkipPolicy::Bounds::Ready && !late.crossedOutro(104, 110)
        && !late.inOutro(119), "duration first arriving inside the outro disables outro skipping for the play");
    SkipPolicy tooShort{15, 10};
    check(tooShort.updateBounds(20, true, 0) == SkipPolicy::Bounds::Invalid
        && tooShort.updateBounds(20, true, 0) == SkipPolicy::Bounds::Ready && !tooShort.enabled(),
        "overlapping ranges invalidate once during the play");
}
