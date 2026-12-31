#include "navigationpreview.h"
#include "framingpad.h"
#include "capture/captureservice.h"
#include "video/videowidget.h"

NavigationPreview::NavigationPreview(Player &player, VideoWidget &video, CaptureService &captures, FramingPad &pad)
    : QObject(&pad), player_(player), video_(video), captures_(captures), pad_(pad)
{
    // Let the engine's clock and the rendered frame settle in either order.
    // A change of view alone never restarts this one-shot timer.
    settle_.setSingleShot(true);
    settle_.setInterval(45);
    connect(&settle_, &QTimer::timeout, this, &NavigationPreview::capture);
    connect(&pad_, &FramingPad::mapActivityChanged, this, &NavigationPreview::setActive);
    connect(this, &NavigationPreview::imageReady, this, &NavigationPreview::publish, Qt::QueuedConnection);
}

void NavigationPreview::setActive(bool active)
{
    if (active == bool(observations_)) return;
    if (active) {
        observations_ = std::make_unique<QObject>();
        auto *watch = observations_.get();
        const auto changed = [this] { refresh(); };
        connect(&player_, &Player::mediaChanged, watch, changed);
        connect(&player_, &Player::pausedChanged, watch, changed);
        connect(&player_, &Player::positionChanged, watch, changed);
        connect(&player_, &Player::videoTransformChanged, watch, changed);
        connect(&player_, &Player::detailsChanged, watch, changed);
        connect(&player_, &Player::frameStepSubmitted, watch, [this] {
            waitForNewBuffer_ = video_.bufferRevision();
            refresh();
        });
        connect(&player_, &Player::seekActivityChanged, watch, [this] {
            if (player_.seekInProgress()) waitForNewBuffer_ = video_.bufferRevision();
            refresh();
        });
        connect(&video_, &VideoWidget::rendererReadyChanged, watch, changed);
        connect(&video_, &VideoWidget::frameSwapped, watch, changed);
        connect(&captures_, &CaptureService::referenceChanged, watch, changed);
    } else {
        // No per-swap callbacks, timer, or retained image while the picture page is hidden.
        observations_.reset();
    }
    refresh();
}

std::optional<NavigationPreview::Frame> NavigationPreview::currentFrame() const
{
    if (!observations_ || !player_.paused() || !player_.pauseTarget() || player_.seekInProgress()
        || player_.frameStepInProgress() || !player_.videoTransformReady() || video_.allocatedBufferSize().isEmpty()
        || video_.bufferRevision() == waitForNewBuffer_
        || !video_.canCaptureTransform(player_.videoTransformVersion())
        || captures_.display() == CaptureService::Display::Reference)
        return std::nullopt;
    // libmpv may redraw the same paused frame long after a seek or rotation.
    // Use the buffer revision as a readiness barrier, not as a content identity.
    const Frame key{player_.playbackIdentity(), player_.videoTransformVersion(), player_.position(), video_.allocatedBufferSize(),
                    player_.mediaProperty(QStringLiteral("sid")), player_.mediaProperty(QStringLiteral("sub-visibility")),
                    player_.mediaProperty(QStringLiteral("sub-scale")), player_.mediaProperty(QStringLiteral("sub-delay"))};
    // The right-hand image in a comparison is the live frame. Only keep a
    // completed, matching thumbnail. Never start or accept a read mid-split.
    if (captures_.comparing() && (pad_.preview().isNull() || frame_ != key)) return std::nullopt;
    // A redraw notification can arrive between reading and publishing an
    // unchanged paused frame. It only postpones new reads, not a matching image.
    if (frame_ != key && video_.renderedBufferSize().isEmpty()) return std::nullopt;
    return key;
}

void NavigationPreview::refresh()
{
    const auto next = currentFrame();
    if (frame_ == next) {
        if (frame_ && !pad_.preview().isNull()) ++counts_.hits;
        return;
    }
    ++request_;
    // A queued reply will be accounted for at publish, even if obsolete.
    if (settle_.isActive()) ++counts_.canceled;
    settle_.stop();
    frame_ = next;
    pad_.setPreview({});
    pending_ = frame_.has_value();
    if (pending_) {
        ++counts_.requests;
        peakPending_ = qMax(peakPending_, queuedReplies_ + 1);
        settle_.start();
        if (trace_) trace_("navArm", request_);
    }
}

void NavigationPreview::capture()
{
    if (trace_) trace_("navFire", request_);
    if (pending_ && video_.renderedBufferSize().isEmpty()) {
        // frameSwapped will arm a fresh request once the pixels are readable.
        ++counts_.canceled;
        pending_ = false;
        frame_.reset();
        return;
    }
    if (!pending_ || frame_ != currentFrame()) {
        if (pending_) ++counts_.canceled;
        refresh();
        return;
    }
    const auto request = request_;
    ++queuedReplies_;
    auto image = video_.navigationImage();
    if (trace_) trace_("navReady", request);
    emit imageReady(request, std::move(image));
}

void NavigationPreview::publish(quint64 request, QImage image)
{
    if (trace_) trace_("navPublish", request);
    --queuedReplies_;
    if (!pending_ || request != request_ || frame_ != currentFrame()) {
        ++counts_.stale;
        refresh();
        return;
    }
    pending_ = false;
    if (image.isNull()) {
        // Retain the key after failure. Do not retry on each pan or repaint.
        ++counts_.failed;
        return;
    }
    ++counts_.published;
    pad_.setPreview(std::move(image));
    if (trace_) trace_("navPublished", request);
}
