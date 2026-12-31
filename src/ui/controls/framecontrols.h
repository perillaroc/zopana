#pragma once

#include <QWidget>

class CaptureService;
class Player;
class PlayerActions;
class QLabel;
class QToolButton;

class FrameControls final : public QWidget
{
    Q_OBJECT
public:
    FrameControls(Player &player, PlayerActions &actions, CaptureService &captures);

protected:
    bool event(QEvent *event) override;

private:
    void updateReference();
    void updateHint();
    void updateThumbnail();

    Player &player_;
    CaptureService &captures_;
    QLabel *thumbnail_, *time_, *hint_;
    QToolButton *pin_, *clear_, *current_;
    QWidget *modes_;
    qint64 thumbnailKey_ = 0;
};
