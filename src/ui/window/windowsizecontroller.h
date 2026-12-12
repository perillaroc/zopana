#pragma once

#include "windowwidgets.h"
#include "settings/preferences.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <optional>

class QScreen;
class QWindow;

class WindowSizeController final : public QObject
{
    Q_OBJECT
public:
    explicit WindowSizeController(WindowWidgets widgets);
    WindowSizePolicy policy() const { return sizePolicy_; }
    double lastVideoScale() const { return lastVideoScale_; }
    void setPolicy(WindowSizePolicy policy, double scale);
    bool hasVideo() const { return !videoSize_.isEmpty(); }
    void setVideoSize(QSize size);
    void watchWindowScreen();
    void beginMove() { movingWindow_ = true; }
    void endMove();
    void manualResize();
    void resumeResize();

signals:
    void policyChanged();
    void interactiveResizeChanged(bool active);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void scheduleVideoResize(std::optional<double> requestedScale = std::nullopt);
    void cancelVideoResize();
    void resizeForVideo();

    const WindowWidgets ui_;
    QTimer videoResizeTimer_;
    QSize videoSize_;
    WindowSizePolicy sizePolicy_ = WindowSizePolicy::LastGeometry;
    double lastVideoScale_ = 1;
    QPointer<QWindow> watchedWindow_;
    QMetaObject::Connection screenChanged_, workAreaChanged_;
    QPointer<QScreen> sizingScreen_;
    std::optional<double> requestedVideoScale_;
    bool applyingVideoResize_ = false;
    bool videoResizeDeferred_ = false, movingWindow_ = false;
    bool resizingWindow_ = false;
    int playlistDockExtent_ = 0;
};
