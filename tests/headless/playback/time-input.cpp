#include "checks.h"
#include "ui/dialogs/playbackdialogs.h"

void runChecks(const QDir &)
{
    for (auto [text, seconds] : {std::pair{"1:02:03.125", 3723.125}, {"02:03.5", 123.5}, {"12.001", 12.001}, {"0", 0.0}})
        check(PlaybackDialogs::parseTime(text) == std::optional(seconds), QString("time syntax %1").arg(text));
    for (auto text : {"", "-1", "1:60", "1:00:60", "nan", "1e9", "1:2:3:4", "1.0001", "1.2:3", "abc"})
        check(!PlaybackDialogs::parseTime(text), QString("reject invalid time %1").arg(text));
}
