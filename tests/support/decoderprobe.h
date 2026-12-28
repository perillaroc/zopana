#pragma once

#include "playbackevents.h"

class DecoderProbe
{
public:
    DecoderProbe(Player &player, PlaybackEvents::Clock clock)
        : player_(player), handle_(player.handle()), clock_(std::move(clock)),
          events_(player, clock_, PlaybackEvents::Mode::Decoder) {}

    QJsonObject request(const QString &path)
    {
        if (path != "no" && path != "d3d11va-copy")
            throw std::runtime_error("unrecognized decoder request");
        const int code = mpv_set_property_string(handle_, "hwdec", path.toUtf8().constData());
        return {{"requested", path}, {"code", code}, {"error", mpv_error_string(code)}, {"setting", get("hwdec")}};
    }

    QString get(const char *property) const
    {
        auto *text = mpv_get_property_string(handle_, property);
        const auto result = QString::fromUtf8(text);
        mpv_free(text);
        return result;
    }

    QString current() const { return get("hwdec-current"); }
    qint64 restartUs() const { return events_.restartUs(); }

    QJsonObject format() const
    {
        return {{"decoder", current()}, {"codec", get("current-tracks/video/codec")},
                {"profile", get("current-tracks/video/codec-profile")},
                {"source", get("current-tracks/video/format-name")},
                {"decoded", get("video-dec-params/pixelformat")}, {"output", get("video-out-params/pixelformat")},
                {"matrix", get("video-out-params/colormatrix")}, {"levels", get("video-out-params/colorlevels")},
                {"primaries", get("video-out-params/primaries")}, {"transfer", get("video-out-params/gamma")},
                {"audio", get("aid")}, {"subtitle", get("sid")},
                {"fps", get("container-fps")}, {"threads", get("vd-lavc-threads")}};
    }

    // Limit path changes to the ready interval of this file. Decoder state while
    // opening a file or tearing down its predecessor is not a playback sample.
    void beginSteps()
    {
        identity_ = player_.playbackIdentity();
        begin_ = clock_();
        first_ = current();
    }

    QJsonObject endSteps() const
    {
        if (identity_ != player_.playbackIdentity() || !identity_.entry || first_.isEmpty())
            throw std::runtime_error("step study changed playback identity");
        auto data = format();
        data["entry"] = identity_.entry;
        data["generation"] = qint64(identity_.generation);
        data["epoch"] = qint64(identity_.renderEpoch);
        data["firstDecoder"] = first_;
        data["beginUs"] = begin_;
        data["endUs"] = clock_();
        return data;
    }

    QJsonArray takeEvents() { return events_.take(); }

private:
    Player &player_;
    mpv_handle *handle_;
    PlaybackEvents::Clock clock_;
    Player::PlaybackIdentity identity_;
    qint64 begin_ = 0;
    QString first_;
    PlaybackEvents events_;
};
