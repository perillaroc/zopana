#pragma once

#include "ui/controls/framingpad.h"
#include "ui/controls/navigationpreview.h"
#include "video/videowidget.h"

#include <QJsonObject>
#include <functional>
#include <utility>

// Observe production scheduling and readback sites without enabling a second
// rendering path. A metadata-only reader has vid=no and is not a Player.
class NavigationProbe
{
public:
    explicit NavigationProbe(FramingPad &pad) : preview_(*pad.findChild<NavigationPreview *>()) {}

    // Leave the same FramingPad, layout and input path in place for the
    // geometry-only arm of the timing comparison.
    bool useGeometryOnly()
    {
        return !preview_.observations_ && QObject::disconnect(&preview_.pad_, &FramingPad::mapActivityChanged,
                                                              &preview_, &NavigationPreview::setActive);
    }

    void observe(std::function<void(const char *, quint64)> trace) { preview_.trace_ = std::move(trace); }

    // Hold a real, completed readback outside the normal queued connection, then
    // submit that same result through the production gate after a newer reply.
    void delayNext()
    {
        QObject::disconnect(&preview_, &NavigationPreview::imageReady, &preview_, &NavigationPreview::publish);
        delay_ = QObject::connect(&preview_, &NavigationPreview::imageReady, &preview_,
            [this](quint64 serial, QImage image) {
                held_ = std::pair{serial, std::move(image)};
                QObject::disconnect(delay_);
                QObject::connect(&preview_, &NavigationPreview::imageReady, &preview_, &NavigationPreview::publish,
                                 Qt::QueuedConnection);
            });
    }

    ~NavigationProbe() { QObject::disconnect(delay_); }
    bool delayed() const { return held_ && !held_->second.isNull(); }
    void release()
    {
        auto [request, image] = std::move(held_.value());
        held_.reset();
        preview_.publish(request, std::move(image));
    }
    quint64 stale() const { return preview_.counts_.stale; }
    quint64 failed() const { return preview_.counts_.failed; }
    quint64 reads() const { return preview_.video_.navigationReadbacks_; }
    quint64 requests() const { return preview_.counts_.requests; }
    quint64 published() const { return preview_.counts_.published; }
    quint64 hits() const { return preview_.counts_.hits; }
    int pending() const { return preview_.queuedReplies_ + int(preview_.settle_.isActive()); }
    unsigned players() const { return Player::playbackInitializations_.load(); }
    bool accountedFor() const
    {
        return !pending() && requests() == published() + failed() + stale() + preview_.counts_.canceled;
    }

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
    QMetaObject::Connection delay_;
    std::optional<std::pair<quint64, QImage>> held_;
};
