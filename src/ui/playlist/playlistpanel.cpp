#include "playlistpanel.h"
#include "ui/dialogs/playbackdialogs.h"
#include "playlist/playlistmodel.h"
#include "ui/actions/playeractions.h"
#include "ui/actions/playermenu.h"
#include <QAction>
#include <QContextMenuEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QProgressBar>
#include <QScopedValueRollback>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QApplication>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

class PlaylistFilter final : public QSortFilterProxyModel
{
public:
    explicit PlaylistFilter(PlaylistModel &model, QObject *parent) : QSortFilterProxyModel(parent)
    {
        // Only cached title changes call for re-filtering existing rows.
        setDynamicSortFilter(false);
        setSourceModel(&model);
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid()) return {};
        if (role == Qt::FontRole || role == Qt::ForegroundRole) {
            const bool current = QSortFilterProxyModel::data(index, PlaylistModel::CurrentRole).toBool();
            if (role == Qt::FontRole) {
                QFont font = qApp->font();
                font.setBold(current);
                return font;
            }
            if (current) return QBrush(qApp->palette().color(QPalette::Highlight));
            return {};
        }
        return QSortFilterProxyModel::data(index, role);
    }
    QString query() const { return query_; }
    void setQuery(const QString &query)
    {
        beginFilterChange();
        query_ = query;
        pathQuery_ = QDir::fromNativeSeparators(query);
        endFilterChange(Direction::Rows);
    }
    bool moveRows(const QModelIndex &source, int row, int count, const QModelIndex &destination, int before) override
    {
        // Without filtering, proxy rows follow the source order one for one.
        return query_.isEmpty() && sourceModel()->moveRows(mapToSource(source), row, count, mapToSource(destination), before);
    }
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) override
    {
        return query_.isEmpty() && QSortFilterProxyModel::dropMimeData(data, action, row, column, parent);
    }
protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        if (query_.isEmpty()) return true;
        const auto item = sourceModel()->index(row, 0, parent);
        return item.data(PlaylistModel::PathRole).toString().contains(pathQuery_, Qt::CaseInsensitive)
            || item.data(PlaylistModel::TitleRole).toString().contains(query_, Qt::CaseInsensitive);
    }
private:
    QString query_, pathQuery_;
};

namespace {
quint64 itemId(const QModelIndex &index) { return index.data(PlaylistModel::IdRole).toULongLong(); }
}

class PlaylistView final : public QListView
{
public:
    std::function<void(const QList<QUrl> &, int)> externalDrop;
    std::function<void(const QContextMenuEvent &)> showContextMenu;
    void setFiltering(bool filtering)
    {
        setDragDropMode(filtering ? DropOnly : InternalMove);
        setExternalRow(-1);
    }
    void rememberScrollPosition() { topItem_ = indexAt(QPoint(viewport()->width() / 2, 1)); }
    void restoreScrollPosition()
    {
        if (topItem_.isValid()) scrollTo(topItem_, PositionAtTop);
        topItem_ = {};
    }
protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton) event->accept();
        else QListView::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton) event->accept();
        else QListView::mouseReleaseEvent(event);
    }
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::RightButton) event->accept();
        else QListView::mouseDoubleClickEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        showContextMenu(*event);
        event->accept();
    }
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
        else if (dragEnabled()) QListView::dragEnterEvent(event);
        else event->ignore();
    }
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (!event->mimeData()->hasUrls()) {
            if (dragEnabled()) QListView::dragMoveEvent(event);
            else event->ignore();
            return;
        }
        setExternalRow(dropRow(event->position().toPoint()));
        event->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *event) override { setExternalRow(-1); QListView::dragLeaveEvent(event); }
    void dropEvent(QDropEvent *event) override
    {
        if (!event->mimeData()->hasUrls()) {
            if (dragEnabled()) QListView::dropEvent(event);
            else event->ignore();
            return;
        }
        setExternalRow(-1);
        externalDrop(event->mimeData()->urls(), dropRow(event->position().toPoint())); event->acceptProposedAction();
    }
    void startDrag(Qt::DropActions supported) override { if (selectedIndexes().size() == 1) QListView::startDrag(supported); }
    void paintEvent(QPaintEvent *event) override
    {
        QListView::paintEvent(event); if (externalRow_ < 0) return;
        int y = externalRow_ < model()->rowCount() ? visualRect(model()->index(externalRow_, 0)).top()
            : model()->rowCount() ? visualRect(model()->index(model()->rowCount() - 1, 0)).bottom() + 1 : 2;
        y = qBound(2, y, viewport()->height() - 2);
        QPainter painter(viewport()); painter.setPen(QPen(palette().color(QPalette::Highlight), 2)); painter.drawLine(4, y, viewport()->width() - 4, y);
    }
private:
    void setExternalRow(int row)
    {
        externalRow_ = row;
        setProperty("externalDropRow", row);
        viewport()->update();
    }
    int dropRow(QPoint position) const
    {
        if (!dragEnabled()) return -1;
        const auto index = indexAt(position);
        return index.isValid() ? index.row() + (position.y() > visualRect(index).center().y() ? 1 : 0) : model()->rowCount();
    }
    int externalRow_ = -1;
    QPersistentModelIndex topItem_;
};

class PlaylistDelegate final : public QStyledItemDelegate
{
public: using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        const int digits = qMax(2, int(QString::number(index.model()->rowCount()).size()));
        item.text = QStringLiteral("%1.  %2").arg(index.row() + 1, digits, 10, QLatin1Char('0')).arg(item.text);

        const auto *style = item.widget ? item.widget->style() : QApplication::style();
        const auto duration = index.data(PlaylistModel::PlaybackDurationRole);
        if (!duration.isValid()) {
            style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);
            return;
        }

        const auto time = PlaybackDialogs::timestamp(duration.toDouble()).section(QLatin1Char('.'), 0, 0);
        const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, &item, item.widget) + 1;
        const QRect textRect = item.rect.adjusted(margin, 0, -qMax(margin, 8), 0);
        const int labelWidth = textRect.width() - item.fontMetrics.horizontalAdvance(time) - 12;
        item.text = item.fontMetrics.elidedText(item.text, item.textElideMode, qMax(0, labelWidth));
        style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);

        const bool highContrastSelection = item.state.testFlag(QStyle::State_Selected) && qApp->property("playerHighContrast").toBool();
        painter->save();
        painter->setFont(item.font);
        style->drawItemText(painter, textRect, Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, item.palette,
            item.state.testFlag(QStyle::State_Enabled), time, highContrastSelection ? QPalette::HighlightedText : QPalette::Text);
        painter->restore();
    }
};

PlaylistPanel::PlaylistPanel(PlaylistModel &model, PlayerActions &actions, QWidget *parent)
    : QWidget(parent), model_(model), filter_(new PlaylistFilter(model, this))
{
    setObjectName("playlistPanel"); setMinimumWidth(260); setAutoFillBackground(true);
    setAcceptDrops(true);
    auto *layout = new QVBoxLayout(this); layout->setContentsMargins(8, 8, 8, 8); layout->setSpacing(6);
    header_ = new QWidget;
    auto *header = new QHBoxLayout(header_); header->setContentsMargins(0, 0, 0, 0);
    count_ = new QLabel; count_->setObjectName("playlistCount"); header->addWidget(count_, 1);
    auto makeButton = [&actions](PlayerActions::Id id, const QString &name, bool text = false) {
        auto *button = new QToolButton;
        PlayerActions::bindButton(*button, actions.get(id));
        button->setObjectName(name);
        button->setMinimumSize(32, 32); button->setFocusPolicy(Qt::StrongFocus);
        button->setIconSize({16, 16});
        if (text) button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setAccessibleName(actions.get(id)->text()); button->setAccessibleDescription(actions.get(id)->toolTip());
        QObject::connect(actions.get(id), &QAction::changed, button, [button, action = actions.get(id)] {
            button->setAccessibleName(action->text()); button->setAccessibleDescription(action->toolTip());
        }); return button;
    };
    header->addWidget(makeButton(PlayerActions::Playlist, "hidePlaylistButton"));
    layout->addWidget(header_);
    search_ = new QLineEdit;
    search_->setObjectName("playlistSearch");
    search_->setAccessibleName(tr("Search playlist"));
    search_->setPlaceholderText(tr("Search list"));
    search_->setToolTip(tr("Search file name, path or media title"));
    search_->setAccessibleDescription(search_->toolTip());
    search_->setClearButtonEnabled(true);
    search_->setAcceptDrops(false);
    layout->addWidget(search_);
    view_ = new PlaylistView;
    view_->setObjectName("playlistView"); view_->setAccessibleName(tr("Playlist"));
    view_->setModel(filter_); view_->setSelectionMode(QAbstractItemView::ExtendedSelection); view_->setUniformItemSizes(true);
    view_->setItemDelegate(new PlaylistDelegate(view_));
    view_->setDragDropMode(QAbstractItemView::InternalMove); view_->setDefaultDropAction(Qt::MoveAction); view_->setDragDropOverwriteMode(false);
    view_->setTextElideMode(Qt::ElideMiddle); view_->setDropIndicatorShown(true); layout->addWidget(view_, 1);
    auto *emptyLayout = new QVBoxLayout(view_->viewport());
    emptyLayout->setContentsMargins(0, 0, 0, 0);
    emptyAdd_ = makeButton(PlayerActions::Add, "playlistEmptyAddButton");
    emptyAdd_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    emptyLayout->addWidget(emptyAdd_, 0, Qt::AlignCenter);
    noResults_ = new QLabel(tr("No matching files"));
    noResults_->setObjectName("playlistNoResults");
    noResults_->setAttribute(Qt::WA_TransparentForMouseEvents);
    emptyLayout->addWidget(noResults_, 0, Qt::AlignCenter);
    connect(filter_, &QAbstractItemModel::layoutAboutToBeChanged, view_, &PlaylistView::rememberScrollPosition);
    connect(filter_, &QAbstractItemModel::layoutChanged, view_, &PlaylistView::restoreScrollPosition);
    view_->externalDrop = [this](const auto &urls, int row) { emit filesDropped(urls, row); };
    connect(view_, &QListView::doubleClicked, this, [this](const QModelIndex &index) { emit playItem(itemId(index)); });
    connect(view_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &PlaylistPanel::rememberSelection);
    connect(view_->selectionModel(), &QItemSelectionModel::currentChanged, this, &PlaylistPanel::rememberSelection);
    connect(search_, &QLineEdit::textChanged, this, [this](const QString &text) {
        const auto query = text.trimmed();
        if (query != filter_->query()) filterList(query);
    });
    connect(&model, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
        if (filtered() && roles.contains(PlaylistModel::TitleRole)) filterList(filter_->query());
    });
    using Id = PlayerActions::Id;
    auto *menu = new PlayerMenu(view_);
    menu->setObjectName("playlistContextMenu");
    menu->setAccessibleName(tr("Playlist context menu"));
    actions.addMenuActions(*menu, {Id::QueuePlay, Id::QueueRemove});
    menu->addSeparator();
    auto *add = menu->submenu(tr("Add to Playlist"), "playlistAddMenu", "list-plus");
    actions.addMenuActions(*add, {Id::Add, Id::AddFolder, Id::CancelScan});
    auto *move = menu->submenu(tr("Move Selected"), "playlistMoveMenu", "move");
    actions.addMenuActions(*move, {Id::QueueUp, Id::QueueDown});
    move->followActionAvailability();
    auto *sort = actions.playlistSortMenu(menu);
    menu->addMenu(sort);
    sort->followActionAvailability();
    actions.addPlaylistFileMenu(*menu);
    menu->addSeparator();
    auto *order = menu->submenu(tr("Playback Order"), "playlistOrderMenu", "repeat");
    actions.addRepeatModeActions(*order);
    order->addAction(actions.get(Id::ShuffleToggle));
    auto *window = menu->submenu(tr("Playlist Window"), "playlistWindowMenu", "panel-right-open");
    actions.addMenuActions(*window, {Id::PlaylistMode, Id::ClosePlaylist});
    menu->addSeparator();
    menu->addAction(actions.get(Id::QueueClear));
    view_->showContextMenu = [this, menu](const QContextMenuEvent &event) {
        auto position = event.globalPos();
        if (event.reason() == QContextMenuEvent::Keyboard) {
            const auto area = view_->viewport()->rect();
            const auto row = view_->visualRect(view_->currentIndex()).intersected(area);
            position = view_->viewport()->mapToGlobal(row.isEmpty() ? area.center() : row.center());
        } else {
            const auto index = view_->indexAt(event.pos());
            auto *selection = view_->selectionModel();
            {
                const QScopedValueRollback guard(updatingSelection_, true);
                if (!index.isValid()) selection->clear();
                else selection->setCurrentIndex(index, selection->isSelected(index) ? QItemSelectionModel::NoUpdate
                    : QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            }
            rememberSelection();
        }
        view_->setFocus(Qt::PopupFocusReason);
        menu->popup(position);
    };
    scan_ = new QWidget; auto *scanLayout = new QHBoxLayout(scan_); scanLayout->setContentsMargins(0, 0, 0, 0);
    auto *progress = new QProgressBar; progress->setRange(0, 0); progress->setAccessibleName(tr("Scanning folder")); scanLayout->addWidget(progress, 1);
    scanLayout->addWidget(makeButton(PlayerActions::CancelScan, "cancelScanButton", true)); layout->addWidget(scan_); scan_->hide();
    sortProgressRow_ = new QWidget;
    auto *sortProgressLayout = new QHBoxLayout(sortProgressRow_);
    sortProgressLayout->setContentsMargins(0, 0, 0, 0);
    sortProgress_ = new QProgressBar;
    sortProgress_->setObjectName("playlistSortProgress");
    sortProgress_->setAccessibleName(tr("Reading sort information"));
    sortProgress_->setFormat(tr("Reading %v / %m"));
    sortProgressLayout->addWidget(sortProgress_, 1);
    sortProgressLayout->addWidget(makeButton(PlayerActions::CancelSort, "playlistCancelSortButton", true));
    layout->addWidget(sortProgressRow_);
    sortProgressRow_->hide();
    auto *footer = new QHBoxLayout;
    footer->setSpacing(4);
    sortButton_ = new QToolButton;
    sortButton_->setObjectName("playlistSortButton");
    auto *sortMenu = actions.playlistSortMenu(sortButton_);
    sortButton_->setMenu(sortMenu);
    sortButton_->setPopupMode(QToolButton::InstantPopup);
    sortButton_->setMinimumSize(32, 32);
    sortButton_->setIconSize({16, 16});
    sortButton_->setFocusPolicy(Qt::StrongFocus);
    const auto updateSortButton = [this, sortMenu] {
        sortButton_->setIcon(sortMenu->icon());
        sortButton_->setToolTip(sortMenu->title());
        sortButton_->setAccessibleName(sortMenu->title());
    };
    connect(sortMenu->menuAction(), &QAction::changed, sortButton_, updateSortButton);
    footer->addWidget(sortButton_);
    footer->addWidget(makeButton(PlayerActions::RepeatCycle, "playlistRepeatButton"));
    addButton_ = makeButton(PlayerActions::Add, "addFilesButton");
    footer->addWidget(addButton_);
    footer->addWidget(makeButton(PlayerActions::AddFolder, "addFolderButton"));
    footer->addStretch();
    footer->addWidget(makeButton(PlayerActions::PlaylistMode, "playlistModeButton"));
    layout->addLayout(footer);
    setSortOrder({});
    connect(&model, &QAbstractItemModel::rowsInserted, this, &PlaylistPanel::updateList);
    connect(&model, &QAbstractItemModel::rowsRemoved, this, &PlaylistPanel::updateList);
    connect(&model, &QAbstractItemModel::modelReset, this, [this] {
        rememberedIds_.clear();
        rememberedCurrent_ = 0;
        updateList();
    });
    updateList();
}

QListView *PlaylistPanel::view() const { return view_; }
bool PlaylistPanel::filtered() const { return !filter_->query().isEmpty(); }
void PlaylistPanel::setDetached(bool detached) { header_->setVisible(!detached); }

QList<quint64> PlaylistPanel::selectedIds() const
{
    QList<quint64> ids;
    for (const auto &index : view_->selectionModel()->selectedRows()) ids.append(itemId(index));
    return ids;
}
quint64 PlaylistPanel::selectedId() const
{
    const auto ids = selectedIds(); const auto current = itemId(view_->currentIndex());
    return ids.contains(current) ? current : ids.value(0);
}

QModelIndex PlaylistPanel::visibleIndex(quint64 id) const
{
    return filter_->mapFromSource(model_.index(model_.rowOf(id)));
}

void PlaylistPanel::select(quint64 id)
{
    const auto index = visibleIndex(id);
    if (!index.isValid()) return;
    view_->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view_->scrollTo(index, QAbstractItemView::EnsureVisible);
}

void PlaylistPanel::rememberSelection()
{
    if (updatingSelection_) return;
    rememberedIds_ = selectedIds();
    const auto current = itemId(view_->currentIndex());
    rememberedCurrent_ = rememberedIds_.contains(current) ? current : rememberedIds_.value(0);
    emit selectionChanged();
}

void PlaylistPanel::filterList(const QString &query)
{
    {
        const QScopedValueRollback guard(updatingSelection_, true);
        filter_->setQuery(query);
        view_->setFiltering(filtered());
        const QSet<quint64> remembered(rememberedIds_.cbegin(), rememberedIds_.cend());
        QItemSelection visible;
        for (int row = 0; !remembered.isEmpty() && row < filter_->rowCount(); ++row) {
            const auto index = filter_->index(row, 0);
            if (remembered.contains(itemId(index))) visible.select(index, index);
        }
        auto *selection = view_->selectionModel();
        selection->select(visible, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        auto current = visibleIndex(rememberedCurrent_);
        if (!current.isValid() && !visible.isEmpty()) current = visible.first().topLeft();
        selection->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
        if (current.isValid()) view_->scrollTo(current, QAbstractItemView::EnsureVisible);
    }
    updateList();
}

void PlaylistPanel::updateList()
{
    const int visible = filter_->rowCount(), total = model_.rowCount();
    const auto title = filtered() ? tr("Playlist · %1 / %2").arg(visible).arg(total)
        : tr("Playlist · %n item(s)", nullptr, int(total));
    count_->setText(title);
    setWindowTitle(title);
    emptyAdd_->setVisible(total == 0);
    addButton_->setVisible(total != 0);
    search_->setVisible(total != 0 || filtered());
    noResults_->setVisible(total != 0 && visible == 0);
    emit selectionChanged();
}

void PlaylistPanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void PlaylistPanel::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasUrls()) return;
    emit filesDropped(event->mimeData()->urls(), -1);
    event->acceptProposedAction();
}
void PlaylistPanel::setScanning(bool busy) { scan_->setVisible(busy); }

void PlaylistPanel::setSortOrder(std::optional<PlaylistSort> sort)
{
    sortButton_->menu()->setTitle(tr("Sort Playlist (%1)").arg(PlayerActions::sortLabel(sort)));
}

void PlaylistPanel::setSortProgress(int done, int total, bool verifying)
{
    if (!total) {
        sortProgressRow_->hide();
        return;
    }
    const int maximum = verifying ? 0 : total;
    if (sortProgressRow_->isHidden() || sortProgress_->maximum() != maximum || !done) {
        sortProgress_->setRange(0, maximum);
        sortProgress_->setAccessibleName(verifying ? tr("Checking file versions") : tr("Reading sort information"));
        sortProgress_->setValue(0);
        sortProgressRow_->show();
    }
    if (!verifying && (done == total || !progressUpdate_.isValid() || progressUpdate_.elapsed() >= 80)) {
        sortProgress_->setValue(done);
        progressUpdate_.start();
    }
}
