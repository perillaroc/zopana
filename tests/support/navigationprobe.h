#pragma once

#include "ui/controls/framingpad.h"
#include "ui/controls/navigationpreview.h"
#include "video/videowidget.h"

#include <QJsonObject>

// Observe production scheduling and readback sites without enabling a second
// rendering path. A metadata-only reader has vid=no and is not a Player.
class NavigationProbe
{
public:
    explicit NavigationProbe(FramingPad &pad) : preview_(*pad.findChild<NavigationPreview *>()) {}

    quint64 reads() const { return preview_.video_.navigationReadbacks_; }
    quint64 requests() const { return preview_.counts_.requests; }
    quint64 published() const { return preview_.counts_.published; }
    quint64 hits() const { return preview_.counts_.hits; }
    int pending() const { return preview_.queuedReplies_ + int(preview_.settle_.isActive()); }
    unsigned players() const { return Player::playbackInitializations_.load(); }

    QJsonObject counters() const
    {
        const auto &stats = preview_.counts_;
        return {{"requests", qint64(requests())}, {"readbacks", qint64(reads())}, {"hits", qint64(hits())},
                {"published", qint64(published())}, {"failed", qint64(stats.failed)},
                {"canceled", qint64(stats.canceled)}, {"stale", qint64(stats.stale)},
                {"pending", pending()}, {"peakPending", preview_.peakPending_}, {"players", int(players())},
                {"cached", int(!preview_.pad_.preview().isNull())}};
    }

private:
    NavigationPreview &preview_;
};
