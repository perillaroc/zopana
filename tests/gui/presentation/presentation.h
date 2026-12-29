#pragma once

#include "dividertiming.h"
#include "measurements.h"
#include "video/videowidget.h"

#include <QDir>
#include <QJsonObject>

class Player;

class PresentationStudy
{
public:
    void prepare(VideoWidget &video, const QDir &output);
    bool exercise(Player &player, QWidget &window, VideoWidget &video, const QDir &fixtures, QJsonObject &details);
    bool finish(QJsonObject &details) const;

private:
    bool measure(Player &player, VideoWidget &video, const QDir &fixtures, QJsonObject &details);
    std::unique_ptr<Measurements> measurements_;
    std::unique_ptr<DividerTiming> drags_;
    QString fault_ = "none", scenario_;
    int rounds_ = 0;
    bool readback_ = false, traceLoads_ = false, eventLoop_ = false;
    bool traceEngine_ = false, finished_ = false;
#ifdef ZOPANA_TEST_D3D11
    std::shared_ptr<const D3D11Widget::Counters> counters_;
#endif
};
