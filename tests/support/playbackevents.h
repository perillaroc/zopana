#pragma once

#include "playback/player.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMutex>
#include <atomic>
#include <functional>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

// A separate event client for the same player. Observe on a worker even if
// file loading or a synchronous call blocks the Qt event loop.
class PlaybackEvents
{
public:
    using Clock = std::function<qint64()>;
    using Sampler = std::function<QJsonObject()>;

    enum class Mode { Timing, Details, Decoder };

    PlaybackEvents(Player &player, Clock clock, Mode mode, Sampler sample = {})
        : client_(mpv_create_client(player.handle(), "playback_events"), &mpv_destroy),
          clock_(std::move(clock)), sample_(std::move(sample))
    {
        if (!client_ || (mode == Mode::Details && mpv_request_log_messages(client_.get(), "v") < 0))
            throw std::runtime_error("cannot observe loading events");
        if (mode == Mode::Decoder
            && (mpv_observe_property(client_.get(), 1, "hwdec-current", MPV_FORMAT_STRING) < 0
                || mpv_request_log_messages(client_.get(), "warn") < 0))
            throw std::runtime_error("cannot observe decoder changes");
        listener_ = std::jthread([this, mode](std::stop_token stop) {
            const double timeout = mode == Mode::Decoder ? -1 : .05;
            while (!stop.stop_requested()) observe(*mpv_wait_event(client_.get(), timeout));
        });
    }

    ~PlaybackEvents()
    {
        listener_.request_stop();
        mpv_wakeup(client_.get());
        listener_.join();
    }

    qint64 restartUs() const { return restartUs_.load(); }

    QJsonArray take()
    {
        QMutexLocker lock(&mutex_);
        if (lost_) throw std::runtime_error("playback event overflow");
        return std::exchange(events_, QJsonArray{});
    }

private:
    void observe(const mpv_event &event)
    {
        const auto time = clock_();
        QJsonObject row;
        switch (event.event_id) {
        case MPV_EVENT_START_FILE:
            entry_ = static_cast<mpv_event_start_file *>(event.data)->playlist_entry_id;
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<mpv_event_end_file *>(event.data);
            row["ended"] = qint64(end->playlist_entry_id);
            row["reason"] = int(end->reason);
            row["error"] = end->error;
            break;
        }
        case MPV_EVENT_NONE: // Worker liveness, even when no engine notification is pending.
        case MPV_EVENT_FILE_LOADED:
        case MPV_EVENT_VIDEO_RECONFIG:
        case MPV_EVENT_AUDIO_RECONFIG:
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            restartUs_ = time;
            break;
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *property = static_cast<mpv_event_property *>(event.data);
            row["decoder"] = property->format == MPV_FORMAT_STRING && property->data
                ? QString::fromUtf8(*static_cast<char **>(property->data)) : QString();
            break;
        }
        case MPV_EVENT_LOG_MESSAGE: {
            const auto *message = static_cast<mpv_event_log_message *>(event.data);
            row["module"] = message->prefix;
            row["message"] = QString::fromUtf8(message->text).trimmed();
            break;
        }
        case MPV_EVENT_QUEUE_OVERFLOW:
            lost_ = true;
            return;
        default:
            return;
        }
        row["event"] = event.event_id == MPV_EVENT_NONE ? "poll" : mpv_event_name(event.event_id);
        if (sample_ && (time - lastSample_ >= 50000 || event.event_id == MPV_EVENT_START_FILE
                        || event.event_id == MPV_EVENT_FILE_LOADED || event.event_id == MPV_EVENT_END_FILE)) {
            row["process"] = sample_();
            lastSample_ = time;
        }
        row["observedUs"] = time;
        row["entry"] = entry_;
        QMutexLocker lock(&mutex_);
        if (events_.size() < 32768) events_.append(row);
        else lost_ = true;
    }

    std::unique_ptr<mpv_handle, decltype(&mpv_destroy)> client_;
    Clock clock_;
    Sampler sample_;
    qint64 lastSample_ = -50000;
    std::atomic<bool> lost_ = false;
    std::atomic<qint64> restartUs_ = 0;
    qint64 entry_ = -1;
    QMutex mutex_;
    QJsonArray events_;
    std::jthread listener_;
};
