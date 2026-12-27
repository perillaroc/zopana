#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <array>

class QAction;
class QLabel;
class QMenu;
class QSlider;
class QTabWidget;
class QToolButton;
class CaptureService;
class FramingPad;
class Player;
class PlayerActions;
class VideoWidget;

class ControlWindow final : public QWidget
{
    Q_OBJECT
public:
    ControlWindow(QWidget &main, Player &player, PlayerActions &actions, VideoWidget &video,
                  QMenu &chapters, CaptureService &captures);

signals:
    void framingPageHidden();

protected:
    void closeEvent(QCloseEvent *event) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    QWidget *createPlaybackPage(PlayerActions &actions, QMenu &chapters);
    QWidget *createFramingPage(PlayerActions &actions);
    QToolButton *iconButton(const char *name, const char *icon, const QString &description);
    void syncVisibility(bool activate = false);
    void ensureOnScreen();
    void updatePlayback();
    bool viewAvailable() const;
    void updateView();
    void cancelPan();
    bool handleFullViewButton(QEvent *event);

    QWidget &main_;
    Player &player_;
    VideoWidget &video_;
    QAction *toggle_;
    QPointer<QWidget> returnFocus_;
    QTabWidget *tabs_;
    QToolButton *rate_, *loopA_, *loopB_;
    QLabel *notice_;
    QLabel *zoomValue_;
    FramingPad *panPad_ = nullptr;
    QWidget *panModes_ = nullptr;
    QSlider *zoom_;
    QWidget *framingPage_, *framingControls_;
    QToolButton *fullViewButton_;
    QToolButton *centerButton_;
    std::array<QToolButton *, 4> panButtons_{};
    QTimer noticeTimer_;
    bool placed_ = false, viewReady_ = false;
};
