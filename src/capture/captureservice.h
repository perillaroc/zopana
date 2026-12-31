#pragma once
#include "playback/player.h"
#include "video/videowidget.h"

#include <QObject>
#include <QImage>
#include <functional>
#include <optional>

class CaptureService final : public QObject
{
    Q_OBJECT
public:
    enum class Display { Current, Reference, Comparison };
    struct ViewportFrame {
        QImage image;
        double position = 0;
    };

    CaptureService(Player &player, VideoWidget &video, QObject *parent = nullptr);
    void source();
    void viewport();
    bool canCaptureViewport() const;
    QImage viewportImage();
    bool canPinReference() const;
    bool hasReference() const { return reference_.has_value(); }
    Display display() const { return display_; }
    bool comparing() const { return display_ == Display::Comparison; }
    bool canCompare() const;
    int comparisonColumn() const { return column_; }
    void setComparisonColumn(int column);
    void toggleComparison();
    const ViewportFrame *pinnedReference() const { return reference_ ? &reference_->frame : nullptr; }
    const ViewportFrame *shownReference() const;
    bool pinReference();
    void toggleReference();
    void showLiveViewport();
    void clearReference();
    void setDirectory(const QString &path) { directory_ = path; }
    QString directory() const { return directory_; }
    QString lastSaved() const { return lastSaved_; }
signals:
    void saved(const QString &path, bool workerThread);
    void failed(const QString &message);
    void referenceChanged();
    void comparisonColumnChanged(int column);
    void referenceInvalidated();

private:
    friend class ComparisonProbe;
    // Optional benchmark hook. Encoder events are delivered on the worker.
    std::function<void(const char *)> trace_;
    struct ReferenceFrame {
        ViewportFrame frame;
        Player::PlaybackIdentity playback;
        VideoWidget::Framing framing;
        quint64 transform;
        QSize texture;
    };

    ViewportFrame liveViewport();
    ViewportFrame displayedViewport();
    void updateReferenceFraming();
    void write(QImage image, quint64 generation, quint64 epoch, quint64 transformVersion,
               const QString &media, double position, const QString &kind, int rotation = 0);
    Player &player_;
    VideoWidget &video_;
    QString directory_, lastSaved_;
    std::optional<ReferenceFrame> reference_;
    Display display_ = Display::Current;
    int column_ = 0;
    quint64 priorBuffer_ = 0;
};
