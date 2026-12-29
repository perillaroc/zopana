#pragma once

#include "playback/player.h"

#include <QTimer>
#include <functional>
#include <memory>
#include <optional>

class CaptureService;
class FramingPad;
class VideoWidget;

// One outstanding request and one small image, owned by the F7 navigator.
class NavigationPreview final : public QObject
{
    Q_OBJECT
public:
    NavigationPreview(Player &player, VideoWidget &video, CaptureService &captures, FramingPad &pad);

signals:
    void imageReady(quint64 request, QImage image);

private:
    friend class NavigationProbe;
    std::function<void(const char *, quint64)> trace_;
    struct Frame {
        Player::PlaybackIdentity playback;
        quint64 transform;
        double position;
        QSize bufferSize;
        QVariant subtitle, visibility, scale, delay;
        bool operator==(const Frame &) const = default;
    };
    void setActive(bool active);
    std::optional<Frame> currentFrame() const;
    void refresh();
    void capture();
    void publish(quint64 request, QImage image);

    Player &player_;
    VideoWidget &video_;
    CaptureService &captures_;
    FramingPad &pad_;
    std::unique_ptr<QObject> observations_;
    std::optional<Frame> frame_;
    QTimer settle_;
    quint64 waitForNewBuffer_ = 0;
    quint64 request_ = 0;
    bool pending_ = false;
    int queuedReplies_ = 0, peakPending_ = 0;
    struct {
        quint64 requests = 0, hits = 0, canceled = 0, stale = 0, published = 0, failed = 0;
    } counts_;
};
