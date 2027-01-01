#include "videosurface.h"
#include "referenceoverlay.h"
#include "ui/actions/playeractions.h"
#include "video/videowidget.h"

#include <QAction>
#include <QApplication>
#include <QFontInfo>
#include <QHBoxLayout>
#include <QPushButton>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
// A sibling of the OpenGL widget: never part of the captured video framebuffer.
class ViewOutline final : public QWidget
{
public:
    explicit ViewOutline(VideoWidget &video, QWidget *parent) : QWidget(parent)
    {
        setObjectName("viewOutline");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
        connect(&video, &VideoWidget::viewChanged, this, [this, &video] {
            setBounds(video.geometry(), video.fullViewOutline(), false);
        });
        connect(&video, &VideoWidget::selectionOutlineChanged, this, [this, &video](QRectF bounds) {
            setBounds(video.geometry(), bounds, true);
        });
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(0, 0, 0, 190), 3, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        // Qt can start raster workers for a few pixels on many scanlines.
        // Keep the translucent stroke in short bands. Extend its ends past
        // each clip by the pen width so no new horizontal edges are visible.
        painter.save();
        const auto area = bounds_.adjusted(-2, -2, 2, 2).toAlignedRect();
        const int band = qMax(1, int(12 / devicePixelRatioF()));
        for (int y = area.top(); y <= area.bottom(); y += band) {
            const QRect stripe(area.x(), y, area.width(), band);
            painter.setClipRect(stripe);
            painter.drawRect(bounds_.intersected(stripe.adjusted(0, -3, 0, 3)));
        }
        painter.restore();
        // Draw once to preserve the dash phase around the rectangle.
        painter.setPen(QPen(Qt::white, 1, selecting_ ? Qt::DashLine : Qt::SolidLine));
        painter.drawRect(bounds_);
    }

private:
    void setBounds(QRect geometry, QRectF bounds, bool selecting)
    {
        if (bounds.isEmpty()) {
            if (!isHidden()) hide();
            return;
        }
        setGeometry(geometry);
        selecting_ = selecting;
        bounds_ = bounds;
        show();
        update();
    }

    QRectF bounds_;
    bool selecting_ = false;
};
}

VideoSurface::VideoSurface(VideoWidget *video, QWidget *parent) : QWidget(parent), video_(video)
{
    setObjectName("videoSurface");
    video_->setParent(this);
    referenceImage_ = new ReferenceOverlay(*video_, this);
    new ViewOutline(*video_, this);
    referenceNotice_ = new QLabel(this);
    referenceNotice_->setObjectName("referenceFrameNotice");
    referenceNotice_->setAttribute(Qt::WA_TransparentForMouseEvents);
    referenceNotice_->setTextFormat(Qt::PlainText);
    referenceNotice_->setMargin(10);
    referenceNotice_->hide();
    osd_ = new QLabel(this); osd_->setObjectName("playerOsd"); osd_->setTextFormat(Qt::PlainText);
    osd_->setAttribute(Qt::WA_TransparentForMouseEvents); osd_->setWordWrap(true);
    osd_->setAutoFillBackground(true); osd_->hide();
    osd_->setAccessibleName(tr("Playback notification"));
    osdTimer_.setSingleShot(true);
    connect(&osdTimer_, &QTimer::timeout, this, [this] {
        // A temporary notification (e.g. adding related episodes) may have
        // replaced the opening notice while libmpv was still loading.
        if (!openingNotice_.isEmpty()) {
            showOsd("loading", tr("%1\n%2 s elapsed · Select Stop to cancel")
                .arg(openingNotice_, QString::number(openingTime_.elapsed() / 1000)), 1000);
            return;
        }
        // During a pan, hiding the notice between moves can take an extra
        // swap. Share the next view update, with a fallback if motion stops.
        if (!zoomHidePending_ && video_->panningPicture() && osd_->property("kind") == "zoom") {
            zoomHidePending_ = true;
            osdTimer_.start(32);
            return;
        }
        dismissOsd();
    });
    connect(video_, &VideoWidget::viewChanged, this, [this] {
        if (zoomHidePending_) dismissOsd("zoom");
        if (video_->fullViewPreviewActive()) {
            showOsd("preview", tr("Return to view · %1×").arg(video_->previewReturnScale(), 0, 'f', 2));
            osdTimer_.stop();
        } else {
            dismissOsd("preview");
        }
    });
    captureFolder_ = new QToolButton(this); captureFolder_->setObjectName("captureFolderButton");
    captureFolder_->setMinimumSize(100,32); captureFolder_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); captureFolder_->hide();
    setupResumePrompt();
}

void VideoSurface::setupResumePrompt()
{
    resumePrompt_ = new QWidget(this);
    resumePrompt_->setObjectName("resumePrompt");
    resumePrompt_->setAutoFillBackground(true);
    auto *layout = new QVBoxLayout(resumePrompt_);
    resumeText_ = new QLabel;
    resumeText_->setWordWrap(true);
    resumeText_->setTextFormat(Qt::PlainText);
    layout->addWidget(resumeText_);

    auto *row = new QHBoxLayout;
    resumeButton_ = new QPushButton(tr("Continue"));
    resumeButton_->setObjectName("resumeContinueButton");
    resumeButton_->setDefault(true);
    auto *start = new QPushButton(tr("Start Over"));
    start->setObjectName("resumeStartButton");
    row->addWidget(resumeButton_);
    row->addWidget(start);
    layout->addLayout(row);
    resumePrompt_->hide();
    connect(resumeButton_, &QPushButton::clicked, this, [this] { emit resumeChosen(true); });
    connect(start, &QPushButton::clicked, this, [this] { emit resumeChosen(false); });
}

void VideoSurface::positionResumePrompt()
{
    resumePrompt_->setFixedWidth(qBound(220, width() - 48, 480));
    resumePrompt_->adjustSize();
    resumePrompt_->move((width() - resumePrompt_->width()) / 2, overlayTop());
}

void VideoSurface::showResumePrompt(int seconds)
{
    resumeText_->setText(tr("Resume from %1:%2:%3?\nPlayback starts from the beginning after 8 seconds.")
        .arg(seconds / 3600, 2, 10, QChar('0')).arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0')));
    positionResumePrompt();
    resumePrompt_->show();
    resumePrompt_->raise();
    resumeButton_->setFocus();
}

void VideoSurface::hideResumePrompt()
{
    const bool focused = resumePrompt_->isAncestorOf(QApplication::focusWidget());
    resumePrompt_->hide();
    if (focused) video_->setFocus();
}

void VideoSurface::setControls(QWidget *controls) { controls_ = controls; arrange(); }

void VideoSurface::setOpenAction(QAction *open)
{
    emptyState_ = new QWidget(this);
    auto *layout = new QVBoxLayout(emptyState_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto *button = new QToolButton;
    button->setObjectName("emptyOpenButton");
    PlayerActions::bindButton(*button, open);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setIconSize({16, 16});
    button->setMinimumHeight(32);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setAccessibleName(open->text());
    layout->addWidget(button, 0, Qt::AlignHCenter);
    auto *drop = new QLabel(tr("or drop a video here"));
    drop->setObjectName("emptyDropHint");
    layout->addWidget(drop, 0, Qt::AlignHCenter);
    emptyState_->adjustSize();
    emptyState_->hide();
}

void VideoSurface::setEmptyState(bool empty)
{
    empty_ = empty;
    positionEmptyState();
}

void VideoSurface::setFullscreen(bool fullscreen, int topInset)
{
    fullscreen_ = fullscreen;
    if (topInset_ != topInset) {
        topInset_ = topInset;
    }
    arrange();
}

void VideoSurface::setOpeningNotice(const QString &notice)
{
    openingNotice_ = notice;
    if (notice.isEmpty()) {
        dismissOsd("loading");
        return;
    }
    openingTime_.start();
    showOsd("loading", notice, 3000);
}

void VideoSurface::showOsd(const QString &kind, const QString &text, int milliseconds)
{
    if (kind == "zoom" && osd_->isVisible() && osd_->property("kind") == "reference") return;
    zoomHidePending_ = false;
    captureFolder_->hide();
    osd_->setProperty("kind", kind); osd_->setText(text); osd_->setAccessibleDescription(text);
    positionNotices();
    osd_->show(); raiseNotice(osd_); osdTimer_.start(milliseconds);
}

void VideoSurface::showOpacityOsd(int percent, bool dragging)
{
    showOsd("opacity", tr("Window opacity %1%").arg(percent));
    if (dragging) osdTimer_.stop();
}

void VideoSurface::showToggleOsd(const QString &label, bool enabled)
{
    showOsd("toggle", (enabled ? tr("%1: On") : tr("%1: Off")).arg(label));
}

bool VideoSurface::dismissOsd(const QString &kind)
{
    if (osd_->isHidden() || (!kind.isEmpty() && osd_->property("kind") != kind)) return false;
    zoomHidePending_ = false;
    osdTimer_.stop();
    osd_->hide();
    captureFolder_->hide();
    return true;
}
void VideoSurface::showCaptureSaved(const QString &path, QAction *openFolder)
{
    showOsd("capture",tr("Saved: %1").arg(path),4000);
    PlayerActions::bindButton(*captureFolder_, openFolder);
    captureFolder_->setAccessibleName(openFolder->text());
    captureFolder_->adjustSize(); captureFolder_->show(); raiseNotice(captureFolder_);
}

void VideoSurface::setReferenceFrame(const QImage &image, const QString &notice, int column, const QString &compactNotice)
{
    const bool showing = !image.isNull();
    referenceImage_->setFrame(image, column);
    referenceNotice_->setAccessibleName(notice);
    if (showing) {
        referenceNotice_->setFont(font());
        referenceNotice_->setMargin(10);
        referenceNotice_->setText(notice);
        if (!compactNotice.isEmpty() && (referenceNotice_->sizeHint().width() > width() - 48
            || referenceNotice_->sizeHint().height() + overlayTop() > video_->height())) {
            referenceNotice_->setText(compactNotice);
            referenceNotice_->setMargin(2);
            auto labelFont = font();
            int pixels = QFontInfo(labelFont).pixelSize();
            while (pixels > 9 && (referenceNotice_->sizeHint().width() > width()
                   || referenceNotice_->sizeHint().height() > video_->height())) {
                labelFont.setPixelSize(--pixels);
                referenceNotice_->setFont(labelFont);
            }
        }
        referenceNotice_->adjustSize();
        raiseNotice(referenceNotice_);
    } else {
        referenceNotice_->clear();
    }
    referenceNotice_->setVisible(showing);
    positionNotices();
}

void VideoSurface::positionNotices()
{
    // At the minimum window size only a single line fits above the playback controls.
    const bool fitOpacity = !fullscreen_ && osd_->property("kind") == "opacity" && referenceNotice_->isHidden();
    const int available = video_->height();
    constexpr int padding = 10;
    const int margin = fitOpacity ? qBound(0, (available - osd_->fontMetrics().height() - 2) / 2, padding) : padding;
    osd_->setMargin(margin);
    osd_->setIndent(padding - margin);
    const int maxWidth = qBound(1, width() - 48, 480);
    const int textWidth = osd_->fontMetrics().size(Qt::TextExpandTabs, osd_->text()).width();
    osd_->setFixedWidth(qMin(maxWidth, textWidth + 2 * padding + 4));
    const int height = osd_->heightForWidth(osd_->width());
    osd_->resize(osd_->width(), fitOpacity ? qMin(height, available) : height);
    referenceNotice_->move(qBound(0, width() - referenceNotice_->width(), 24),
                           qBound(0, available - referenceNotice_->height(), overlayTop()));
    int top = referenceNotice_->isHidden() ? overlayTop() : referenceNotice_->geometry().bottom() + 7;
    if (fitOpacity) top = qMin(top, available - osd_->height());
    osd_->move(24, top);
    captureFolder_->move(24, osd_->geometry().bottom() + 6);
}

void VideoSurface::raiseNotice(QWidget *notice)
{
    if (controls_ && !fullscreen_) notice->stackUnder(controls_);
    else notice->raise();
}

void VideoSurface::positionEmptyState()
{
    if (!emptyState_) return;
    const QRect viewport = video_->geometry();
    const QSize size = emptyState_->size();
    const bool fits = empty_ && viewport.width() >= size.width() && viewport.height() >= size.height();
    if (fits) {
        emptyState_->move(viewport.topLeft() + QPoint((viewport.width() - size.width()) / 2,
                                                     (viewport.height() - size.height()) / 2));
        emptyState_->raise();
    }
    emptyState_->setVisible(fits);
}

void VideoSurface::arrange()
{
    QRect viewport = rect();
    if (controls_) {
        const int height = controls_->sizeHint().height();
        controls_->setGeometry(0, this->height() - height, width(), height);
        if (!fullscreen_) viewport.setBottom(controls_->y() - 1);
        controls_->raise();
    }
    video_->setGeometry(viewport);
    referenceImage_->setGeometry(viewport);
    positionEmptyState();
    positionNotices();
    if (resumePromptOpen()) positionResumePrompt();
}

void VideoSurface::resizeEvent(QResizeEvent *event) { QWidget::resizeEvent(event); arrange(); }
