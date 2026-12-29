#include "captureservice.h"
#include "framecomparison.h"
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageWriter>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>
#include <QTransform>
#include <QtConcurrent/QtConcurrentRun>

namespace {
struct SaveResult { QSharedPointer<QTemporaryFile> image; QString name, error; bool worker = false; };
}
CaptureService::CaptureService(Player &player, VideoWidget &video, QObject *parent) : QObject(parent), player_(player), video_(video)
{
    setObjectName("captureService");
    directory_ = QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath("zopana");
    connect(&player_, &Player::sourceImageReady, this, [this](const QImage &image, quint64 generation, quint64 epoch,
              quint64 transformVersion, int rotation, const QString &path, double position) {
        write(image, generation, epoch, transformVersion, path, position, "source", rotation);
    });
    connect(&player_, &Player::fileOpening, this, &CaptureService::clearReference);
    connect(&player_, &Player::stopping, this, &CaptureService::clearReference);
    connect(&player_, &Player::mediaChanged, this, &CaptureService::updateReferenceFraming);
    connect(&player_, &Player::seekRequested, this, &CaptureService::showLiveViewport);
    connect(&player_, &Player::videoTransformChanged, this, &CaptureService::updateReferenceFraming);
    connect(&player_, &Player::pausedChanged, this, [this](bool paused) {
        if (!paused && comparing()) showLiveViewport();
    });
    const auto awaitFrame = [this] {
        priorBuffer_ = video_.bufferRevision();
        if (comparing()) showLiveViewport();
    };
    connect(&player_, &Player::frameStepSubmitted, this, awaitFrame);
    connect(&player_, &Player::seekActivityChanged, this, [this, awaitFrame] {
        if (player_.seekInProgress()) awaitFrame();
    });
    connect(&player_, &Player::requestSubmitted, this, [this] {
        if (comparing() && (!player_.pauseTarget() || player_.frameStepInProgress())) showLiveViewport();
    });
    connect(&video_, &VideoWidget::zoomSelectionChanged, this, [this] {
        if (comparing() && video_.selectingZoom()) showLiveViewport();
    });
    connect(&video_, &VideoWidget::frameSwapped, this, [this] {
        if (reference_ && video_.renderedBufferSize() != reference_->texture) updateReferenceFraming();
    });
    connect(&video_, &VideoWidget::viewChanged, this, &CaptureService::updateReferenceFraming);
}
void CaptureService::source()
{
    if (canCaptureViewport()) player_.captureSource();
}

bool CaptureService::canCaptureViewport() const
{
    return player_.videoTransformReady() && video_.canCaptureTransform(player_.videoTransformVersion());
}

CaptureService::ViewportFrame CaptureService::liveViewport()
{
    if (!canCaptureViewport()) return {};
    const auto playback = player_.playbackIdentity();
    const auto version = player_.videoTransformVersion();
    const double position = player_.position();
    if (trace_) trace_("readBegin");
    auto image = video_.grabFramebuffer();
    if (trace_) trace_("readEnd");
    if (player_.playbackIdentity() != playback || player_.videoTransformVersion() != version
        || !player_.videoTransformReady()) return {};
    if (image.isNull() || !video_.canCaptureTransform(version)) {
        emit failed(tr("Could not read the current view"));
        return {};
    }
    return {std::move(image), position};
}

CaptureService::ViewportFrame CaptureService::displayedViewport()
{
    if (display_ == Display::Reference) return reference_->frame;
    if (!comparing()) return liveViewport();
    const auto column = column_;
    const auto pinned = reference_->frame.image;
    auto current = liveViewport();
    if (!comparing() || !canCompare() || current.image.isNull()) return {};
    if (trace_) trace_("joinBegin");
    current.image = FrameComparison::compose(pinned, std::move(current.image), column);
    if (trace_) trace_("joinEnd");
    if (current.image.isNull()) emit failed(tr("Could not read the current view"));
    return current;
}

QImage CaptureService::viewportImage()
{
    return displayedViewport().image;
}

void CaptureService::viewport()
{
    auto frame = displayedViewport();
    if (frame.image.isNull()) return;
    write(std::move(frame.image), player_.generation(), player_.renderEpoch(), player_.videoTransformVersion(),
          player_.path(), frame.position, "viewport");
}

bool CaptureService::canPinReference() const
{
    return canCaptureViewport() && !player_.seekInProgress() && !player_.frameStepInProgress()
        && !video_.fullViewPreviewActive() && (video_.fitOnly() || video_.bufferRevision() != priorBuffer_);
}

const CaptureService::ViewportFrame *CaptureService::shownReference() const
{
    return display_ == Display::Current ? nullptr : &reference_->frame;
}

bool CaptureService::canCompare() const
{
    return reference_ && player_.paused() && player_.pauseTarget() && !video_.selectingZoom()
        && !video_.fitOnly() && canPinReference()
        && reference_->playback == player_.playbackIdentity() && reference_->transform == player_.videoTransformVersion()
        && reference_->texture == video_.renderedBufferSize() && reference_->framing == video_.framing();
}

void CaptureService::toggleComparison()
{
    if (comparing()) {
        showLiveViewport();
        return;
    }
    if (!canCompare()) return;
    display_ = Display::Comparison;
    column_ = FrameComparison::columnAt(.5, reference_->frame.image.width());
    emit referenceChanged();
}

void CaptureService::setComparisonColumn(int column)
{
    if (!comparing()) return;
    column = std::clamp(column, 0, reference_->frame.image.width());
    if (column_ == column) return;
    column_ = column;
    emit comparisonColumnChanged(column_);
}

bool CaptureService::pinReference()
{
    if (!canPinReference()) return false;
    const auto framing = video_.framing();
    auto frame = liveViewport();
    if (frame.image.isNull() || video_.framing() != framing || frame.image.size() != framing.viewportPixels) return false;
    reference_ = ReferenceFrame{std::move(frame), player_.playbackIdentity(), framing,
                                player_.videoTransformVersion(), video_.renderedBufferSize()};
    if (comparing()) display_ = Display::Current;
    emit referenceChanged();
    return true;
}

void CaptureService::toggleReference()
{
    if (!reference_ || video_.fullViewPreviewActive()) return;
    display_ = display_ == Display::Reference ? Display::Current : Display::Reference;
    emit referenceChanged();
}

void CaptureService::showLiveViewport()
{
    if (display_ == Display::Current) return;
    display_ = Display::Current;
    emit referenceChanged();
}

void CaptureService::clearReference()
{
    if (!reference_) return;
    display_ = Display::Current;
    reference_.reset();
    emit referenceChanged();
}

void CaptureService::updateReferenceFraming()
{
    if (!reference_) return;
    if (player_.state() != Player::State::Loaded || !video_.rendererReady()
        || player_.playbackIdentity() != reference_->playback) {
        clearReference();
    } else if (player_.videoTransformVersion() != reference_->transform
               || (video_.fitOnly() && !reference_->texture.isEmpty())
               || (!video_.renderedBufferSize().isEmpty() && video_.renderedBufferSize() != reference_->texture)) {
        clearReference();
        emit referenceInvalidated();
    } else if (video_.fullViewPreviewActive()) {
        showLiveViewport();
    } else if (video_.framing() != reference_->framing) {
        clearReference();
        emit referenceInvalidated();
    }
}
void CaptureService::write(QImage image, quint64 generation, quint64 epoch, quint64 transformVersion,
                           const QString &media, double position, const QString &kind, int rotation)
{
    if (image.isNull()) { emit failed(tr("No frame is available to save")); return; }
    const QString directory = directory_;
    QString stem = QFileInfo(media).completeBaseName().left(80);
    stem.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])")), "_");
    const auto name = QStringLiteral("%1-%2s-%3-").arg(stem).arg(position,0,'f',3).arg(kind);
    auto *guiThread = QThread::currentThread();
    auto *watcher = new QFutureWatcher<SaveResult>(this);
    connect(watcher, &QFutureWatcher<SaveResult>::finished, this, [this,watcher,generation,epoch,transformVersion] {
        if (trace_) trace_("callback");
        const auto result = watcher->result(); watcher->deleteLater();
        if (generation != player_.generation() || epoch != player_.renderEpoch() || transformVersion != player_.videoTransformVersion()) return;
        if (!result.error.isEmpty()) { emit failed(result.error); return; }
        const QFileInfo temp(result.image->fileName());
        const auto path = temp.dir().filePath(result.name + temp.suffix() + ".png");
        if (!result.image->rename(path)) {
            emit failed(tr("Could not finalize the screenshot: %1").arg(result.image->errorString()));
            return;
        }
        result.image->setAutoRemove(false);
        lastSaved_ = path; emit saved(path,result.worker);
    });
    if (trace_) trace_("saveSubmit");
    watcher->setFuture(QtConcurrent::run([image = std::move(image),directory,name,guiThread,rotation,trace = trace_]() mutable {
        if (trace) trace("saveWorker");
        SaveResult result; result.worker = QThread::currentThread() != guiThread;
        result.name = name;
        if (!QDir().mkpath(directory)) { result.error = tr("Could not create the screenshot folder: %1").arg(directory); return result; }
        auto file = QSharedPointer<QTemporaryFile>::create(QDir(directory).filePath(".capture.XXXXXXXXXXXX"));
        if (!file->open()) { result.error = tr("Could not write the screenshot: %1").arg(file->errorString()); return result; }
        if (trace) trace("saveOpened");
        if (rotation) image = image.transformed(QTransform().rotate(rotation));
        QImageWriter writer(file.data(),"PNG");
        if (trace) trace("encodeBegin");
        const bool encoded = writer.write(image);
        if (trace) trace("encoded");
        if (!encoded || !file->flush()) { result.error = tr("Could not save the screenshot: %1").arg(writer.errorString()); return result; }
        if (trace) trace("flushed");
        file->close(); result.image = std::move(file); return result;
    }));
    if (trace_) trace_("saveScheduled");
}
