#pragma once

#include "ui/actions/playeractions.h"
#include "video/videowidget.h"

#include <QWidget>

class FramingPad;

class SavedViews final : public QWidget
{
    Q_OBJECT
public:
    explicit SavedViews(PlayerActions &actions, VideoWidget &video, FramingPad &pad);

    struct Command {
        VideoWidget::ViewSlot slot;
        int number;
        PlayerActions::Id save, recall;
    };
    static constexpr Command commands[] = {
        {VideoWidget::ViewSlot::First, 1, PlayerActions::SaveView1, PlayerActions::RecallView1},
        {VideoWidget::ViewSlot::Second, 2, PlayerActions::SaveView2, PlayerActions::RecallView2}
    };
};
