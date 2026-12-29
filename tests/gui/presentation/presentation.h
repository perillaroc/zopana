#pragma once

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
    QString fault_ = "none";
#ifdef ZOPANA_TEST_D3D11
    std::shared_ptr<const D3D11Widget::Counters> counters_;
#endif
};
