#pragma once

#include "ui/window/referenceoverlay.h"
#include "video/videowidget.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QMouseEvent>
#include <memory>
#include <stdexcept>

// Observe the existing eight-step gesture without scheduling paints or reading
// pixels. Close each observation at the next move (or button release), even
// when no painting or submission has occurred.
class DividerTiming final : public QObject
{
public:
    explicit DividerTiming(VideoWidget &video)
    {
        auto *overlay = video.window()->findChild<ReferenceOverlay *>();
        auto *divider = video.window()->findChild<QWidget *>("comparisonDivider");
        if (!overlay || !divider) throw std::runtime_error("missing comparison widgets");
#ifdef ZOPANA_TEST_D3D11
        counters_ = video.counters();
#endif
        moves_.reserve(96 * 8);
        clock_.start();
        divider->installEventFilter(this);
        connect(overlay, &ReferenceOverlay::columnRequested, this, [this](int column) {
            if (active_) active_->column = column;
        });
        connect(overlay, &ReferenceOverlay::painted, this, [this](int column) {
            if (active_ && active_->column == column && active_->paint < 0) active_->paint = us();
        });
        connect(&video, &VideoWidget::frameSwapped, this, [this] {
            if (active_ && active_->paint >= 0 && active_->divider >= 0 && active_->submit < 0)
                active_->submit = us();
        });
    }

    bool finish(QJsonObject &details) const
    {
        QJsonArray rows;
        for (const auto &v : moves_) {
            rows.append(QJsonObject{{"round", v.round}, {"column", v.column}, {"startUs", v.start},
                                    {"paintUs", v.paint}, {"dividerUs", v.divider}, {"submitUs", v.submit},
                                    {"endUs", v.end}, {"copies", v.copies}});
        }
        details["dividerMoves"] = rows;
        return !active_ && !pressed_ && round_ == 96 && moves_.size() == 96 * 8;
    }

private:
    qint64 us() const { return clock_.nsecsElapsed() / 1000; }
    int copies() const
    {
#ifdef ZOPANA_TEST_D3D11
        return counters_->copies;
#else
        return 0;
#endif
    }

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Paint && active_ && active_->divider < 0) active_->divider = us();
        if (event->type() == QEvent::MouseButtonPress) {
            ++round_;
            pressed_ = true;
        }
        const bool release = event->type() == QEvent::MouseButtonRelease;
        if (!pressed_ || (!release && event->type() != QEvent::MouseMove)) return false;
        if (!release && !static_cast<QMouseEvent *>(event)->buttons().testFlag(Qt::LeftButton)) return false;
        const auto now = us();
        if (active_) {
            active_->end = now;
            active_->copies = copies() - active_->copies;
            active_ = nullptr;
        }
        if (release) {
            pressed_ = false;
        } else {
            moves_.append(Move{round_, copies(), now});
            active_ = &moves_.last();
        }
        return false;
    }

    struct Move {
        int round, copies;
        qint64 start, paint = -1, divider = -1, submit = -1, end = -1;
        int column = -1;
    };
    QElapsedTimer clock_;
    QList<Move> moves_;
    Move *active_ = nullptr;
    int round_ = 0;
    bool pressed_ = false;
#ifdef ZOPANA_TEST_D3D11
    std::shared_ptr<const D3D11Widget::Counters> counters_;
#endif
};
