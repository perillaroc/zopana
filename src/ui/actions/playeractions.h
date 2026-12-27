#pragma once

#include "playlist/playlistsort.h"
#include "playlist/repeatmode.h"

#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <QKeySequence>
#include <array>
#include <initializer_list>
#include <optional>

class QAction;
class QActionGroup;
class QKeyEvent;
class QMenu;
class QToolButton;
class QWidget;
class VideoWidget;
class PlayerMenu;

class PlayerActions final : public QObject
{
    Q_OBJECT
public:
    enum class Scope { Window, Viewing, Queue, DetachedPlaylist, CurrentLayer, FullscreenKeys };
    static Scope shortcutScope(const QAction *action);
    static QString scopeLabel(Scope scope);

    enum Id { Open, Retry, PlayPause, ResetView, Fullscreen, Escape,
              FeatureMode, StandardMode, Quit, About,
              Stop, BackSmall, ForwardSmall, BackMedium, ForwardMedium, BackLarge, ForwardLarge,
              SeekStart, SeekEnd, SeekGoto, VolumeUp, VolumeDown, Mute, InputMode, ZoomIn, ZoomOut, Shortcuts,
              Add, AddFolder, CancelScan, Previous, Next, Playlist, PlaylistMode, ClosePlaylist,
              QueuePlay, QueueRemove, QueueUp, QueueDown, QueueClear,
              OrderSequential, OrderSingle, OrderList, OrderRandom, RepeatCycle, ShuffleToggle,
              AudioNext, AudioDelayLess, AudioDelayMore, AudioDelayReset,
              SubLoad, SubToggle, SubNext, SubDelayLess, SubDelayMore, SubDelayReset, SubScaleUp, SubScaleDown, SubScaleReset,
              RateLess, RateMore, RateReset, RateHalf, RateThreeQuarter, Rate125, Rate150, Rate200, Rate300, Pitch,
              FrameForward, FrameBackward, LoopA, LoopB, LoopClear, CaptureSource, CaptureViewport, CaptureFolder, MediaInfo, FileLocation, AlwaysOnTop, Settings, ClearHistory,
              SkipToggle, SkipIntro, SkipOutro, SkipSettings,
              RotateNext, RotatePrevious, RotateReset, Scale50, Scale100, Scale150, Scale200, ScaleFit,
              SortFileNameAsc, SortTitleAsc, SortExtensionAsc, SortFolderAsc, SortPathAsc, SortSizeAsc, SortModifiedAsc,
              SortCreatedAsc, SortDurationAsc, SortResolutionAsc, SortAddedAsc,
              SortFileNameDesc, SortTitleDesc, SortExtensionDesc, SortFolderDesc, SortPathDesc, SortSizeDesc, SortModifiedDesc,
              SortCreatedDesc, SortDurationDesc, SortResolutionDesc, SortAddedDesc,
              SortAgain, ReverseQueue, ShuffleQueue, CancelSort, ControlWindowToggle,
              PreviousChapter, NextChapter, UndoSeek, OpenPlaylistFile, AppendPlaylistFile, ExportPlaylistFile,
              HoldFullView, CopyViewport, PinReferenceFrame, ToggleReferenceFrame, ClearReferenceFrame,
              CaptureSettings, LanguageSettings, OpacityUp, OpacityDown, OpacityToggle,
              ZoomToSelection, UndoSelection, SaveView1, RecallView1, SaveView2, RecallView2,
              ActualPixels, CompareFrames, Count };
    PlayerActions(QWidget &window, VideoWidget &video, QWidget &surface);
    QAction *get(Id id) const { return actions_[id]; }
    static void bindButton(QToolButton &button, QAction *action);
    QAction *repeatModeAction(RepeatMode mode) const;
    void addMenuActions(QMenu &menu, std::initializer_list<Id> ids) const;
    void addRepeatModeActions(QMenu &menu) const;
    void setPlaybackOrderState(RepeatMode mode, bool shuffleEnabled);
    void addPlaylistFileMenu(PlayerMenu &parent) const;
    PlayerMenu *playlistSortMenu(QWidget *parent) const;
    void setPlaylistSortState(PlaylistSort last, int count);
    static QString sortLabel(std::optional<PlaylistSort> sort);
    void setMediaState(bool loaded, bool paused, bool replayable, bool hasVideo, bool retryable);
    void setFullscreen(bool fullscreen);
    void refreshIcons();
    static void refreshToolTip(QAction &action);
    void setSeekable(bool seekable);
    void setSeekSteps(int small, int medium, int large);
    static bool isRelativeSeek(Id id) { return id >= BackSmall && id <= ForwardLarge; }
    bool viewingInputAllowed() const;
    QAction *timelineAction(const QKeyEvent &event) const;
    void triggerSeekKey(QAction &action, const QKeyEvent &event);
    void seekTimelineStep(int seconds, const QKeyEvent &event);
    QString timelineDescription() const;
    void setVolumeEnabled(bool enabled);
    void setMuted(bool muted);
    void attachPlaylist(QWidget &window, QWidget &view);
    QVariantMap defaultBindings() const { return defaults_; }
    static QString normalizedKey(const QString &key);
    QString bindingError(const QString &id,const QStringList &keys) const;
    QStringList conflicts(const QString &id,const QStringList &keys,const QVariantMap &overrides) const;
    QVariantMap resolvedBindings(const QVariantMap &overrides, QStringList *ignored = nullptr) const;
    QStringList applyBindings(const QVariantMap &overrides);

signals:
    void invoked();
    void bindingsChanged();
    void seekStepsChanged();
    void seekRelativeRequested(int seconds, bool continuing);
    void playlistSortRequested(PlaylistSort sort);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    QStringList bindingConflicts(const QString &id, const QStringList &keys, const QVariantMap &bindings) const;
    bool watching() const;
    QAction *relativeSeekAction(const QKeyEvent &event) const;
    bool continuesSeekKey(const QKeyEvent &event);
    QWidget &window_, &surface_;
    QPointer<VideoWidget> video_;
    QActionGroup *sortDirectionActions_, *sortFieldActions_;
    std::array<QAction *, Count> actions_{};
    std::array<QString, Count> appliedIconNames_;
    qint64 iconPaletteKey_ = 0;
    QPointer<QObject> composing_;
    QPointer<QWidget> queue_, playlistWindow_;
    QVariantMap defaults_;
    std::array<int, 3> seekSteps_{};
    int seekKey_ = 0;
    bool continuingSeekKey_ = false;
    int fullViewKey_ = 0;
    quint32 fullViewScanCode_ = 0;
};
