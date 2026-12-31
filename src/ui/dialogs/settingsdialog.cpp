#include "settingsdialog.h"
#include "app/uilanguage.h"
#include "ui/actions/playeractions.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace {
class SettingsTreeDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem item(option);
        initStyleOption(&item, index);
        constexpr int padding = 8;
        QRect label = item.rect.adjusted(2, 3, -2, -3);
        if (label.width() <= 2 * padding) return;
        const auto text = item.fontMetrics.elidedText(item.text, Qt::ElideRight, label.width() - 2 * padding);
        label.setWidth(item.fontMetrics.horizontalAdvance(text) + 2 * padding);

        const bool selected = item.state.testFlag(QStyle::State_Selected);
        const bool highContrast = qApp->property("playerHighContrast").toBool();
        const auto textRole = selected && highContrast ? QPalette::HighlightedText : QPalette::Text;
        painter->save();
        if (selected) {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(item.palette.brush(highContrast ? QPalette::Highlight : QPalette::Midlight));
            painter->drawRoundedRect(label, 4, 4);
        }
        if (item.state.testFlag(QStyle::State_HasFocus)) {
            const auto focusRole = selected && highContrast ? QPalette::HighlightedText : QPalette::Highlight;
            painter->fillRect(QRect(label.left() + 2, label.center().y() - 5, 2, 11), item.palette.brush(focusRole));
        }
        painter->setFont(item.font);
        item.widget->style()->drawItemText(painter, label.adjusted(padding, 0, -padding, 0),
            Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, item.palette,
            item.state.testFlag(QStyle::State_Enabled), text, textRole);
        painter->restore();
    }
};

class SettingsTree final : public QTreeWidget
{
public:
    explicit SettingsTree(QWidget *parent) : QTreeWidget(parent)
    {
        setSelectionBehavior(QAbstractItemView::SelectItems);
        setItemDelegate(new SettingsTreeDelegate(this));
    }

protected:
    QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex &, const QEvent *) const override
    {
        // Keep the active page selected while keyboard navigation moves the current item.
        return QItemSelectionModel::NoUpdate;
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        auto *item = currentItem();
        if (!item || (event->modifiers() & ~Qt::KeypadModifier)) {
            QTreeWidget::keyPressEvent(event);
            return;
        }
        QTreeWidgetItem *next = nullptr;
        switch (event->key()) {
        case Qt::Key_Up: next = itemAbove(item); break;
        case Qt::Key_Down: next = itemBelow(item); break;
        case Qt::Key_Home: next = topLevelItem(0); break;
        case Qt::Key_End: next = topLevelItem(topLevelItemCount() - 1); break;
        case Qt::Key_Right:
            if (item->childCount()) {
                if (item->isExpanded()) next = item->child(0);
                else item->setExpanded(true);
            }
            break;
        case Qt::Key_Left:
            if (item->isExpanded()) item->setExpanded(false);
            else next = item->parent();
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            emit itemClicked(item, 0);
            break;
        default:
            QTreeWidget::keyPressEvent(event);
            return;
        }
        if (next) {
            setCurrentItem(next, 0, QItemSelectionModel::NoUpdate);
            scrollToItem(next);
        }
        event->accept();
    }

    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override
    {
        const auto hasNextSibling = [this](const QModelIndex &item) {
            return item.row() + 1 < model()->rowCount(item.parent());
        };
        const int x = rect.right() + 1 - indentation() / 2;
        const int y = rect.center().y();
        const auto guide = palette().color(qApp->property("playerHighContrast").toBool()
            ? QPalette::Text : QPalette::PlaceholderText);
        painter->save();
        // Qt can paint selection in the indentation before drawing these branches.
        painter->fillRect(rect, palette().base());
        painter->setPen(QPen(guide, 1, Qt::DotLine));
        const int top = !index.parent().isValid() && index.row() == 0 ? y : rect.top();
        painter->drawLine(x, top, x, hasNextSibling(index) ? rect.bottom() : y);
        painter->drawLine(x, y, rect.right() - 2, y);
        int ancestorX = x;
        for (auto parent = index.parent(); parent.isValid(); parent = parent.parent()) {
            ancestorX -= indentation();
            if (hasNextSibling(parent)) painter->drawLine(ancestorX, rect.top(), ancestorX, rect.bottom());
        }
        if (model()->hasChildren(index)) {
            const QRect button(x - 5, y - 5, 11, 11);
            painter->fillRect(button, palette().base());
            painter->setPen(guide);
            painter->drawRect(button);
            painter->drawLine(x - 3, y, x + 3, y);
            if (!isExpanded(index)) painter->drawLine(x, y - 3, x, y + 3);
        }
        painter->restore();
    }
};

QFormLayout *formLayout(QWidget *page)
{
    auto *layout = new QFormLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setVerticalSpacing(12);
    layout->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    return layout;
}

QStringList displayKeys(const QStringList &keys)
{
    QStringList result;
    for (const auto &key : keys) {
        const auto sequence = QKeySequence::fromString(key, QKeySequence::PortableText);
        auto text = sequence.toString(QKeySequence::NativeText);
        const auto arrow = sequence[0].key();
        if (arrow == Qt::Key_Left || arrow == Qt::Key_Right) {
            const auto name = QKeySequence(arrow).toString(QKeySequence::NativeText);
            if (!name.isEmpty() && text.endsWith(name))
                text.replace(text.size() - name.size(), name.size(), arrow == Qt::Key_Left ? u'←' : u'→');
        }
        result.append(text);
    }
    return result;
}
}

SettingsDialog::SettingsDialog(const Preferences &preferences, UiLanguage activeLanguage, PlayerActions &actions,
                               std::function<bool(const Preferences &, const SettingsEdits &)> apply,
                               std::function<void()> clear, QWidget *parent)
    : QDialog(parent), activeLanguage_(activeLanguage), draft_(preferences), actions_(actions), apply_(std::move(apply))
{
    setObjectName("settingsDialog");
    setWindowTitle(tr("Settings"));
    resize(760, 490);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *content = new QHBoxLayout;
    content->setSpacing(0);
    layout->addLayout(content, 1);
    tree_ = new SettingsTree(this);
    tree_->setObjectName("settingsTree");
    tree_->setAccessibleName(tr("Settings categories"));
    tree_->setHeaderHidden(true);
    tree_->setIndentation(20);
    tree_->setUniformRowHeights(true);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    content->addWidget(tree_);
    pages_ = new QStackedWidget(this);
    pages_->setObjectName("settingsPages");
    content->addWidget(pages_, 1);

    const auto addGroup = [this](const QString &title) {
        auto *item = new QTreeWidgetItem(tree_, {title});
        auto font = tree_->font();
        font.setBold(true);
        item->setFont(0, font);
        item->setSizeHint(0, {0, 30});
        item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        return item;
    };
    auto *playback = addGroup(tr("Playback"));
    auto *video = addGroup(tr("Picture and Window"));
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        if (item->childCount()) item->setExpanded(!item->isExpanded());
        else showPage(SettingsPage(item->data(0, Qt::UserRole).toInt()));
    });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
        auto *current = tree_->currentItem();
        if (current && current->parent() == item) tree_->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
    });

    auto *seekPage = addPage(SettingsPage::SeekSteps, playback, tr("Seek Steps"),
        tr("Set how far to seek forward or back. Each step accepts 1–3600 seconds."), "seekSettingsPage");
    auto *seekRows = new QVBoxLayout(seekPage);
    seekRows->setContentsMargins(0, 0, 0, 0);
    seekRows->setSpacing(12);
    const auto secondsSpin = [this](const char *name, const QString &label, int minimum, int maximum,
                                 int Preferences::*field, bool SettingsEdits::*edited) {
        auto *spin = new QSpinBox;
        spin->setObjectName(QString::fromLatin1(name));
        spin->setAccessibleName(label);
        spin->setRange(minimum, maximum);
        spin->setSuffix(tr(" s"));
        spin->setValue(draft_.*field);
        spin->setMaximumWidth(112);
        connect(spin, &QSpinBox::valueChanged, this, [this, field, edited](int seconds) {
            draft_.*field = seconds;
            edits_.*edited = true;
        });
        return spin;
    };
    const auto addStep = [this, seekRows, &secondsSpin](int step, const char *name, const QString &label,
                             int Preferences::*field, bool SettingsEdits::*edited) {
        auto *spin = secondsSpin(name, label, Preferences::minSeekStepSeconds, Preferences::maxSeekStepSeconds, field, edited);
        auto *row = new QHBoxLayout;
        auto *labels = new QVBoxLayout;
        labels->setSpacing(4);
        auto *caption = new QLabel(label);
        caption->setBuddy(spin);
        labels->addWidget(caption);
        auto *binding = new QLabel;
        binding->setProperty("secondary", true);
        labels->addWidget(binding);
        seekBindings_[step] = binding;
        row->addLayout(labels, 1);
        row->addWidget(spin);
        seekRows->addLayout(row);
        return spin;
    };
    seekSmall_ = addStep(0, "seekSmallSpin", tr("Small"), &Preferences::seekSmallSeconds, &SettingsEdits::seekSmallSeconds);
    seekMedium_ = addStep(1, "seekMediumSpin", tr("Medium"), &Preferences::seekMediumSeconds, &SettingsEdits::seekMediumSeconds);
    seekLarge_ = addStep(2, "seekLargeSpin", tr("Large"), &Preferences::seekLargeSeconds, &SettingsEdits::seekLargeSeconds);
    seekRows->addStretch();

    auto *skip = addPage(SettingsPage::SkipPlayback, playback, tr("Skip Intro and Outro"),
        tr("Changes apply when opening or replaying a file. Turning off skipping keeps your durations. Set a duration to 0 to play that section."), "skipSettingsPage");
    auto *skipForm = formLayout(skip);
    const auto skipCheck = [this](const char *name, const QString &label, bool Preferences::*field, bool SettingsEdits::*edited) {
        auto *check = new QCheckBox(label);
        check->setObjectName(QString::fromLatin1(name));
        check->setChecked(draft_.*field);
        connect(check, &QCheckBox::toggled, this, [this, field, edited](bool enabled) {
            draft_.*field = enabled;
            edits_.*edited = true;
        });
        return check;
    };
    skipEnabled_ = skipCheck("skipEnabledCheck", tr("Enable Intro and Outro Skipping"), &Preferences::skipEnabled, &SettingsEdits::skipEnabled);
    introEnabled_ = skipCheck("introEnabledCheck", tr("Skip Intro"), &Preferences::introEnabled, &SettingsEdits::introEnabled);
    outroEnabled_ = skipCheck("outroEnabledCheck", tr("Skip Outro"), &Preferences::outroEnabled, &SettingsEdits::outroEnabled);
    introSeconds_ = secondsSpin("introSecondsSpin", tr("Intro duration"), 0, Preferences::maxSkipSeconds,
        &Preferences::introSeconds, &SettingsEdits::introSeconds);
    outroSeconds_ = secondsSpin("outroSecondsSpin", tr("Outro duration"), 0, Preferences::maxSkipSeconds,
        &Preferences::outroSeconds, &SettingsEdits::outroSeconds);
    skipForm->addRow(skipEnabled_);
    skipForm->addRow(introEnabled_, introSeconds_);
    skipForm->addRow(outroEnabled_, outroSeconds_);
    const auto syncSkip = [this] {
        const bool enabled = skipEnabled_->isChecked();
        introEnabled_->setEnabled(enabled);
        outroEnabled_->setEnabled(enabled);
        introSeconds_->setEnabled(enabled && introEnabled_->isChecked());
        outroSeconds_->setEnabled(enabled && outroEnabled_->isChecked());
    };
    for (auto *check : {skipEnabled_, introEnabled_, outroEnabled_}) connect(check, &QCheckBox::toggled, this, syncSkip);
    syncSkip();

    auto *history = addPage(SettingsPage::History, playback, tr("History and Resume"),
        tr("Resume is available after 30 seconds of playback with over 30 seconds remaining. Turning off history keeps existing entries."), "historySettingsPage");
    auto *historyForm = formLayout(history);
    history_ = new QCheckBox(tr("Remember recent files and playback positions"));
    history_->setObjectName("historyEnabledCheck");
    history_->setChecked(draft_.recordHistory);
    historyForm->addRow(history_);
    resume_ = new QComboBox;
    resume_->setObjectName("resumePolicyCombo");
    resume_->addItems({tr("Ask before resuming"), tr("Always resume when possible"), tr("Always start over")});
    resume_->setCurrentIndex(draft_.resumePolicy);
    historyForm->addRow(tr("Resume behavior"), resume_);
    auto *clearButton = new QPushButton(tr("Clear Recent Files and Positions Now"));
    clearButton->setObjectName("clearHistoryButton");
    auto *clearRow = new QHBoxLayout;
    clearRow->addWidget(clearButton);
    clearRow->addStretch();
    historyForm->addRow(clearRow);
    auto *historyNote = new QLabel(tr("Recording for the current file resumes the next time you open it manually."));
    historyNote->setProperty("secondary", true);
    historyNote->setWordWrap(true);
    historyForm->addRow(historyNote);
    connect(history_, &QCheckBox::toggled, this, [this] { edits_.recordHistory = true; });
    connect(resume_, &QComboBox::currentIndexChanged, this, [this] { edits_.resumePolicy = true; });
    connect(clearButton, &QPushButton::clicked, this, [this, clear] {
        clear();
        message_->setText(tr("Recent files and positions cleared."));
    });

    auto *related = addPage(SettingsPage::RelatedVideos, playback, tr("Related Videos"),
        tr("When opening a single video, automatically add other videos from the same folder to the playlist."), "relatedVideosSettingsPage");
    auto *relatedForm = formLayout(related);
    relatedVideoMode_ = new QComboBox;
    relatedVideoMode_->setObjectName("relatedVideoModeCombo");
    relatedVideoMode_->addItems({tr("Off"), tr("Similar file names only"), tr("All videos")});
    relatedVideoMode_->setCurrentIndex(int(draft_.relatedVideoMode));
    relatedForm->addRow(tr("Add to playlist"), relatedVideoMode_);
    connect(relatedVideoMode_, &QComboBox::currentIndexChanged, this, [this](int index) {
        draft_.relatedVideoMode = RelatedVideoMode(index);
        edits_.relatedVideoMode = true;
    });

    auto *framing = addPage(SettingsPage::Framing, video, tr("Rotation and Framing"), {}, "framingSettingsPage");
    auto *framingForm = formLayout(framing);
    rotation_ = new QComboBox;
    rotation_->setObjectName("videoRotationCombo");
    for (int degrees : {0, 90, 180, 270}) rotation_->addItem(QStringLiteral("%1°").arg(degrees));
    rotation_->setCurrentIndex(draft_.userRotationDeg / 90);
    framingForm->addRow(tr("Extra rotation"), rotation_);
    autoRotateLandscape_ = new QCheckBox(tr("Automatically rotate landscape videos 90° clockwise"));
    autoRotateLandscape_->setObjectName("autoRotateLandscapeCheck");
    autoRotateLandscape_->setChecked(draft_.autoRotateLandscape);
    framingForm->addRow(autoRotateLandscape_);
    resetViewOnOpen_ = new QCheckBox(tr("Fit the picture to the window when opening a new file"));
    resetViewOnOpen_->setObjectName("resetViewOnOpenCheck");
    resetViewOnOpen_->setChecked(draft_.resetViewOnOpen);
    framingForm->addRow(resetViewOnOpen_);
    connect(rotation_, &QComboBox::currentIndexChanged, this, [this](int index) {
        draft_.userRotationDeg = index * 90;
        edits_.userRotationDeg = true;
    });
    connect(autoRotateLandscape_, &QCheckBox::toggled, this, [this](bool enabled) {
        draft_.autoRotateLandscape = enabled;
        edits_.autoRotateLandscape = true;
    });
    connect(resetViewOnOpen_, &QCheckBox::toggled, this, [this](bool enabled) {
        draft_.resetViewOnOpen = enabled;
        edits_.resetViewOnOpen = true;
    });

    auto *windowSize = addPage(SettingsPage::WindowSize, video, tr("Window Size"), {}, "windowSizeSettingsPage");
    auto *sizeForm = formLayout(windowSize);
    sizePolicy_ = new QComboBox;
    sizePolicy_->setObjectName("windowSizePolicyCombo");
    sizePolicy_->addItems({tr("Keep window size"), tr("Size to video scale"), tr("Fit to Work Area")});
    sizePolicy_->setCurrentIndex(int(draft_.sizePolicy));
    sizeForm->addRow(tr("When opening a video"), sizePolicy_);
    videoScale_ = new QComboBox;
    videoScale_->setObjectName("windowVideoScaleCombo");
    for (int percent : {50, 100, 150, 200}) videoScale_->addItem(QStringLiteral("%1%").arg(percent));
    videoScale_->setCurrentIndex(qRound(draft_.lastVideoScale * 2) - 1);
    videoScale_->setEnabled(draft_.sizePolicy == WindowSizePolicy::VideoScale);
    sizeForm->addRow(tr("Video scale"), videoScale_);
    connect(sizePolicy_, &QComboBox::currentIndexChanged, this, [this](int index) {
        draft_.sizePolicy = WindowSizePolicy(index);
        edits_.sizePolicy = true;
        videoScale_->setEnabled(draft_.sizePolicy == WindowSizePolicy::VideoScale);
    });
    connect(videoScale_, &QComboBox::currentIndexChanged, this, [this](int index) {
        draft_.lastVideoScale = (index + 1) * .5;
        edits_.lastVideoScale = true;
    });

    auto *capture = addPage(SettingsPage::Capture, video, tr("Screenshots"),
        tr("Full frame and current view screenshots are saved as PNG files in this folder."), "captureSettingsPage");
    auto *captureForm = formLayout(capture);
    capture_ = new QLineEdit(draft_.captureDirectory);
    capture_->setObjectName("captureDirectoryEdit");
    capture_->setAccessibleName(tr("Screenshot folder"));
    auto *folder = new QHBoxLayout;
    folder->addWidget(capture_);
    auto *browse = new QPushButton(tr("Browse…"));
    folder->addWidget(browse);
    captureForm->addRow(tr("Screenshot folder"), folder);
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getExistingDirectory(this, tr("Choose Screenshot Folder"), capture_->text());
        if (!path.isEmpty()) capture_->setText(path);
    });
    connect(capture_, &QLineEdit::textChanged, this, [this] { edits_.captureDirectory = true; });

    auto *languages = addPage(SettingsPage::Languages, nullptr, tr("Audio and Subtitles"),
        tr("Enter comma-separated language codes in order of preference. Leave blank to use the default track when opening a file."), "languageSettingsPage");
    auto *languageForm = formLayout(languages);
    audio_ = new QLineEdit(draft_.audioLanguages);
    audio_->setObjectName("audioLanguagesEdit");
    audio_->setPlaceholderText(tr("e.g. jpn,eng,zho"));
    sub_ = new QLineEdit(draft_.subtitleLanguages);
    sub_->setObjectName("subtitleLanguagesEdit");
    sub_->setPlaceholderText(tr("e.g. zho,eng"));
    languageForm->addRow(tr("Preferred audio languages"), audio_);
    languageForm->addRow(tr("Preferred subtitle languages"), sub_);
    connect(audio_, &QLineEdit::textChanged, this, [this] { edits_.audioLanguages = true; });
    connect(sub_, &QLineEdit::textChanged, this, [this] { edits_.subtitleLanguages = true; });

    auto *shortcuts = addPage(SettingsPage::Shortcuts, nullptr, tr("Shortcuts"),
        tr("Select a command and record up to two shortcuts. F11, Enter, Esc and Tab are reserved."), "shortcutSettingsPage");
    auto *keysLayout = new QVBoxLayout(shortcuts);
    keysLayout->setContentsMargins(0, 0, 0, 0);
    filter_ = new QLineEdit;
    filter_->setObjectName("shortcutFilter");
    filter_->setAccessibleName(tr("Filter shortcuts"));
    filter_->setPlaceholderText(tr("Filter by category, command or key"));
    keysLayout->addWidget(filter_);
    table_ = new QTableWidget(0, 3);
    table_->setObjectName("shortcutTable");
    table_->setHorizontalHeaderLabels({tr("Category"), tr("Action"), tr("Shortcut")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table_->verticalHeader()->hide();
    keysLayout->addWidget(table_, 1);
    auto *record = new QHBoxLayout;
    first_ = new QKeySequenceEdit;
    first_->setObjectName("shortcutFirst");
    second_ = new QKeySequenceEdit;
    second_->setObjectName("shortcutSecond");
    for (auto *edit : {first_, second_}) {
        edit->setMaximumSequenceLength(1);
        edit->setAccessibleName(edit == first_ ? tr("First shortcut") : tr("Second shortcut"));
        record->addWidget(edit);
    }
    keysLayout->addLayout(record);
    auto *bindingButtons = new QHBoxLayout;
    setBinding_ = new QPushButton(tr("Set Binding"));
    setBinding_->setObjectName("setBindingButton");
    clearBinding_ = new QPushButton(tr("Clear This Binding"));
    restoreBinding_ = new QPushButton(tr("Restore Default"));
    for (auto *button : {setBinding_, clearBinding_, restoreBinding_}) bindingButtons->addWidget(button);
    bindingButtons->addStretch();
    keysLayout->addLayout(bindingButtons);
    connect(setBinding_, &QPushButton::clicked, this, &SettingsDialog::bind);
    const auto selectedCommand = [this] {
        const auto *item = table_->item(table_->currentRow(), 1);
        return item ? item->data(Qt::UserRole).toString() : QString();
    };
    connect(clearBinding_, &QPushButton::clicked, this, [this, selectedCommand] {
        const auto id = selectedCommand();
        if (!actions_.bindingError(id, {}).isEmpty()) return;
        draft_.shortcuts[id] = QStringList();
        edits_.shortcuts.insert(id);
        applyButton_->setEnabled(true);
        populate();
    });
    connect(restoreBinding_, &QPushButton::clicked, this, [this, selectedCommand] {
        const auto id = selectedCommand();
        if (id.isEmpty()) return;
        draft_.shortcuts.remove(id);
        edits_.shortcuts.insert(id);
        applyButton_->setEnabled(true);
        populate();
    });
    connect(table_, &QTableWidget::currentCellChanged, this, &SettingsDialog::select);
    connect(filter_, &QLineEdit::textChanged, this, &SettingsDialog::populate);

    auto *interfacePage = addPage(SettingsPage::InterfaceLanguage, nullptr, QStringLiteral("语言 / Language"),
        tr("Changes take effect the next time you start zopana."), "interfaceLanguagePage");
    uiLanguage_ = new QComboBox;
    uiLanguage_->setObjectName("interfaceLanguageCombo");
    uiLanguage_->addItem(tr("System default"), int(UiLanguage::System));
    uiLanguage_->addItem(QStringLiteral("English"), int(UiLanguage::English));
    uiLanguage_->addItem(QStringLiteral("简体中文"), int(UiLanguage::SimplifiedChinese));
    uiLanguage_->setCurrentIndex(uiLanguage_->findData(int(draft_.uiLanguage)));
    formLayout(interfacePage)->addRow(tr("Interface language"), uiLanguage_);
    connect(uiLanguage_, &QComboBox::currentIndexChanged, this, [this] { edits_.uiLanguage = true; });

    // Leave room for indentation, the selection highlight and the vertical scrollbar.
    int labelWidth = 0;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
        auto *item = *it;
        const int indent = tree_->indentation() * (item->parent() ? 2 : 1);
        const QFontMetrics metrics(item->font(0).resolve(tree_->font()));
        labelWidth = qMax(labelWidth, indent + metrics.horizontalAdvance(item->text(0)));
    }
    tree_->setFixedWidth(qMax(178, labelWidth + 24 + tree_->verticalScrollBar()->sizeHint().width()));

    auto *footer = new QVBoxLayout;
    footer->setContentsMargins(12, 4, 12, 10);
    footer->setSpacing(4);
    layout->addLayout(footer);
    message_ = new QLabel;
    message_->setObjectName("settingsMessage");
    message_->setWordWrap(true);
    footer->addWidget(message_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
        | QDialogButtonBox::Apply | QDialogButtonBox::RestoreDefaults);
    footer->addWidget(buttons);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("OK"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Reset This Page"));
    auto *all = buttons->addButton(tr("Reset All Settings…"), QDialogButtonBox::ResetRole);
    all->setObjectName("resetAllSettingsButton");
    applyButton_ = buttons->button(QDialogButtonBox::Apply);
    applyButton_->setText(tr("Apply"));
    applyButton_->setEnabled(false);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { this->apply(true); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(applyButton_, &QPushButton::clicked, this, [this] { this->apply(false); });
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, &SettingsDialog::resetPage);
    connect(all, &QPushButton::clicked, this, &SettingsDialog::resetAll);

    const auto enableApply = [this] { applyButton_->setEnabled(true); };
    for (auto *edit : {capture_, audio_, sub_}) connect(edit, &QLineEdit::textChanged, this, enableApply);
    for (auto *check : pages_->findChildren<QCheckBox *>()) connect(check, &QCheckBox::toggled, this, enableApply);
    for (auto *combo : pages_->findChildren<QComboBox *>()) connect(combo, &QComboBox::currentIndexChanged, this, enableApply);
    for (auto *spin : pages_->findChildren<QSpinBox *>()) connect(spin, &QSpinBox::valueChanged, this, enableApply);
    connect(&actions_, &PlayerActions::seekStepsChanged, this, &SettingsDialog::populate);

    playback->setExpanded(true);
    showPage(draft_.settingsPage);
    tree_->setFocus();
    populate();
}

QWidget *SettingsDialog::addPage(SettingsPage page, QTreeWidgetItem *parent, const QString &title,
                               const QString &description, const char *name)
{
    auto *item = parent ? new QTreeWidgetItem(parent, {title}) : new QTreeWidgetItem(tree_, {title});
    item->setData(0, Qt::UserRole, int(page));
    item->setSizeHint(0, {0, 30});
    pageItems_[int(page)] = item;

    auto *panel = new QWidget;
    panel->setObjectName(QString::fromLatin1(name));
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(24, 18, 24, 12);
    layout->setSpacing(10);
    auto *heading = new QLabel(title);
    auto font = heading->font();
    font.setPointSizeF(font.pointSizeF() + 5);
    font.setBold(true);
    heading->setFont(font);
    layout->addWidget(heading);
    if (!description.isEmpty()) {
        auto *note = new QLabel(description);
        note->setProperty("secondary", true);
        note->setWordWrap(true);
        layout->addWidget(note);
    }
    auto *body = new QWidget;
    layout->addWidget(body, 1);
    pages_->insertWidget(int(page), panel);
    return body;
}

SettingsPage SettingsDialog::page() const
{
    return SettingsPage(pages_->currentIndex());
}

void SettingsDialog::showPage(SettingsPage page)
{
    auto *item = pageItems_[int(page)];
    if (auto *parent = item->parent()) parent->setExpanded(true);
    tree_->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect);
    tree_->scrollToItem(item);
    pages_->setCurrentIndex(int(page));
}

void SettingsDialog::resetPage()
{
    resetFields(page(), Preferences::defaults());
    applyButton_->setEnabled(true);
    message_->setText(tr("Page defaults restored. Click Apply or OK to save."));
}

void SettingsDialog::resetFields(SettingsPage page, const Preferences &defaults)
{
    switch (page) {
    case SettingsPage::SeekSteps:
        seekSmall_->setValue(defaults.seekSmallSeconds);
        seekMedium_->setValue(defaults.seekMediumSeconds);
        seekLarge_->setValue(defaults.seekLargeSeconds);
        edits_.seekSmallSeconds = edits_.seekMediumSeconds = edits_.seekLargeSeconds = true;
        break;
    case SettingsPage::SkipPlayback:
        skipEnabled_->setChecked(defaults.skipEnabled);
        introEnabled_->setChecked(defaults.introEnabled);
        outroEnabled_->setChecked(defaults.outroEnabled);
        introSeconds_->setValue(defaults.introSeconds);
        outroSeconds_->setValue(defaults.outroSeconds);
        edits_.skipEnabled = edits_.introEnabled = edits_.outroEnabled = true;
        edits_.introSeconds = edits_.outroSeconds = true;
        break;
    case SettingsPage::History:
        history_->setChecked(defaults.recordHistory);
        resume_->setCurrentIndex(defaults.resumePolicy);
        edits_.recordHistory = edits_.resumePolicy = true;
        break;
    case SettingsPage::RelatedVideos:
        relatedVideoMode_->setCurrentIndex(int(defaults.relatedVideoMode));
        edits_.relatedVideoMode = true;
        break;
    case SettingsPage::Framing:
        rotation_->setCurrentIndex(defaults.userRotationDeg / 90);
        autoRotateLandscape_->setChecked(defaults.autoRotateLandscape);
        resetViewOnOpen_->setChecked(defaults.resetViewOnOpen);
        edits_.userRotationDeg = edits_.autoRotateLandscape = edits_.resetViewOnOpen = true;
        break;
    case SettingsPage::WindowSize:
        sizePolicy_->setCurrentIndex(int(defaults.sizePolicy));
        videoScale_->setCurrentIndex(qRound(defaults.lastVideoScale * 2) - 1);
        edits_.sizePolicy = edits_.lastVideoScale = true;
        break;
    case SettingsPage::Capture:
        capture_->setText(defaults.captureDirectory);
        edits_.captureDirectory = true;
        break;
    case SettingsPage::Languages:
        audio_->setText(defaults.audioLanguages);
        sub_->setText(defaults.subtitleLanguages);
        edits_.audioLanguages = edits_.subtitleLanguages = true;
        break;
    case SettingsPage::Count:
        Q_UNREACHABLE();
    case SettingsPage::InterfaceLanguage:
        uiLanguage_->setCurrentIndex(uiLanguage_->findData(int(defaults.uiLanguage)));
        edits_.uiLanguage = true;
        break;
    case SettingsPage::Shortcuts:
        for (const auto &id : actions_.defaultBindings().keys()) {
            draft_.shortcuts.remove(id);
            edits_.shortcuts.insert(id);
        }
        populate();
        break;
    }
}

void SettingsDialog::resetAll()
{
    QMessageBox confirmation(QMessageBox::Question, tr("Reset All Settings"),
        tr("Reset all preferences and shortcuts? Playback history, media files and saved screenshots will be kept."),
        QMessageBox::Cancel, this);
    auto *reset = confirmation.addButton(tr("Reset All Settings"), QMessageBox::AcceptRole);
    confirmation.exec();
    if (confirmation.clickedButton() != reset) return;

    const auto defaults = Preferences::defaults();
    for (int index = 0; index < pages_->count(); ++index) resetFields(SettingsPage(index), defaults);
    edits_.resetAll = true;
    applyButton_->setEnabled(true);
    message_->setText(tr("All defaults restored. Click Apply or OK to save."));
}

void SettingsDialog::populate()
{
    using Id = PlayerActions::Id;
    const auto bindings = actions_.resolvedBindings(draft_.shortcuts);
    constexpr std::array seekPairs{
        std::pair{Id::BackSmall, Id::ForwardSmall}, std::pair{Id::BackMedium, Id::ForwardMedium},
        std::pair{Id::BackLarge, Id::ForwardLarge}
    };
    for (size_t step = 0; step < seekBindings_.size(); ++step) {
        const auto [back, forward] = seekPairs[step];
        const auto steps = [this, &bindings](Id id) {
            auto keys = displayKeys(bindings.value(actions_.get(id)->objectName()).toStringList());
            return keys.isEmpty() ? tr("Not bound") : keys.join(" / ");
        };
        seekBindings_[step]->setText(QStringLiteral("%1　%2").arg(steps(back), steps(forward)));
    }

    const QMap<QString, QString> groups{
        {"file", tr("File")}, {"play", tr("Playback")}, {"seek", tr("Seek")},
        {"rate", tr("Speed")}, {"frame", tr("Frame Step")}, {"loop", tr("Loop")},
        {"audio", tr("Audio")}, {"sub", tr("Subtitles")}, {"view", tr("Picture")},
        {"window", tr("Window")}, {"queue", tr("Queue")}, {"capture", tr("Capture")},
        {"app", tr("Apply")}, {"chapter", tr("Chapters")}, {"tracks", tr("Audio and Subtitles")}
    };
    const auto query = filter_->text().trimmed();
    const auto *old = table_->item(table_->currentRow(), 1);
    const auto selected = old ? old->data(Qt::UserRole).toString() : QString();
    const QSignalBlocker blocker(table_);
    table_->setRowCount(0);
    int selectRow = 0;
    for (int i = 0; i < PlayerActions::Count; ++i) {
        const auto *action = actions_.get(Id(i));
        const auto id = action->objectName();
        const auto keys = bindings.value(id).toStringList();
        const auto native = displayKeys(keys).join(" / ");
        const auto group = groups.value(id.section('.', 0, 0), tr("Other"));
        // Panel labels can differ from the menu command or describe a whole
        // group of commands. Keep the stable IDs searchable in every language.
        QString panel;
        switch (Id(i)) {
        case Id::SaveView1:
        case Id::SaveView2:
        case Id::RecallView1:
        case Id::RecallView2:
            panel = tr("Saved views");
            break;
        case Id::HoldFullView:
            panel = tr("Preview full frame");
            break;
        case Id::PinReferenceFrame:
        case Id::ToggleReferenceFrame:
        case Id::ClearReferenceFrame:
        case Id::CompareFrames:
            panel = tr("Frame comparison");
            break;
        default:
            break;
        }
        const auto searchable = group + ' ' + id + ' ' + action->text() + ' ' + action->iconText() + ' '
            + panel + ' ' + native + ' ' + keys.join(' ');
        if (!searchable.contains(query, Qt::CaseInsensitive)) continue;
        const int row = table_->rowCount();
        table_->insertRow(row);
        table_->setItem(row, 0, new QTableWidgetItem(group));
        auto *name = new QTableWidgetItem(action->text());
        name->setData(Qt::UserRole, id);
        table_->setItem(row, 1, name);
        table_->setItem(row, 2, new QTableWidgetItem(native));
        if (id == selected) selectRow = row;
    }
    if (table_->rowCount()) table_->selectRow(selectRow);
    select();
}

void SettingsDialog::select()
{
    const auto *item = table_->item(table_->currentRow(), 1);
    const auto id = item ? item->data(Qt::UserRole).toString() : QString();
    const auto keys = actions_.resolvedBindings(draft_.shortcuts).value(id).toStringList();
    first_->setKeySequence(QKeySequence::fromString(keys.value(0), QKeySequence::PortableText));
    second_->setKeySequence(QKeySequence::fromString(keys.value(1), QKeySequence::PortableText));
    const bool editable = item && actions_.bindingError(id, {}).isEmpty();
    for (auto *widget : {static_cast<QWidget *>(first_), static_cast<QWidget *>(second_),
            static_cast<QWidget *>(setBinding_), static_cast<QWidget *>(clearBinding_), static_cast<QWidget *>(restoreBinding_)})
        widget->setEnabled(editable);
}

void SettingsDialog::bind()
{
    const auto *item=table_->item(table_->currentRow(),1); if(!item) return; const auto id=item->data(Qt::UserRole).toString(); QStringList keys;
    for(auto *edit:{first_,second_}) if(!edit->keySequence().isEmpty()) { const auto key=edit->keySequence().toString(QKeySequence::PortableText); if(!keys.contains(key)) keys.append(key); }
    const auto error=actions_.bindingError(id,keys); if(!error.isEmpty()) { message_->setText(error); return; }
    const auto conflicts=actions_.conflicts(id,keys,draft_.shortcuts);
    if(conflicts.contains("window.fullscreen") || conflicts.contains("window.escape")) { message_->setText(tr("This conflicts with a reserved full screen or exit key. Choose another shortcut.")); return; }
    if(!conflicts.isEmpty()) {
        QStringList names; for(const auto &other:conflicts) for(int i=0;i<PlayerActions::Count;++i) { auto *action=actions_.get(PlayerActions::Id(i)); if(action->objectName()==other) names.append(action->text()); }
        QMessageBox box(QMessageBox::Question,tr("Shortcut Conflict"),tr("Conflicts with: %1").arg(names.join(tr(", "))),QMessageBox::NoButton,this);
        auto *replace=box.addButton(tr("Replace Binding"),QMessageBox::AcceptRole); box.addButton(tr("Edit Shortcut"),QMessageBox::RejectRole); box.exec(); if(box.clickedButton()!=replace) return;
        const auto bindings=actions_.resolvedBindings(draft_.shortcuts);
        for(const auto &other:conflicts) { auto previous=bindings.value(other).toStringList(); previous.removeIf([&](const QString &old) { for(const auto &key:keys) if(PlayerActions::normalizedKey(key)==PlayerActions::normalizedKey(old)) return true; return false; }); draft_.shortcuts[other]=previous; edits_.shortcuts.insert(other); }
    }
    draft_.shortcuts[id]=keys; edits_.shortcuts.insert(id); applyButton_->setEnabled(true); message_->setText(tr("Shortcut added to the draft. Click Apply to save.")); populate();
}
void SettingsDialog::apply(bool close)
{
    const auto invalid = [this](SettingsPage page, QLineEdit *field, const QString &message) {
        showPage(page);
        field->setFocus();
        message_->setText(message);
    };
    if (edits_.captureDirectory && !QDir::isAbsolutePath(capture_->text().trimmed())) {
        invalid(SettingsPage::Capture, capture_, tr("The screenshot folder must be an absolute path."));
        return;
    }
    const QRegularExpression languages(QStringLiteral("^(?:[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})?)(?:,(?:[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})?))*$"));
    for (auto [field, edited] : {std::pair{audio_, edits_.audioLanguages}, {sub_, edits_.subtitleLanguages}}) {
        const auto text = field->text().trimmed();
        if (edited && !text.isEmpty() && !languages.match(text).hasMatch()) {
            invalid(SettingsPage::Languages, field, tr("Enter comma-separated language codes such as eng,zho."));
            return;
        }
    }
    draft_.uiLanguage = UiLanguage(uiLanguage_->currentData().toInt());
    draft_.captureDirectory = capture_->text().trimmed();
    draft_.audioLanguages = audio_->text().trimmed();
    draft_.subtitleLanguages = sub_->text().trimmed();
    draft_.recordHistory = history_->isChecked();
    draft_.resumePolicy = resume_->currentIndex();
    if (!apply_(draft_, edits_)) {
        message_->setText(tr("Could not save. Settings were not applied."));
        return;
    }
    edits_ = {};
    applyButton_->setEnabled(false);
    message_->setText(UiTranslations::resolve(draft_.uiLanguage) == activeLanguage_
        ? tr("Settings applied.") : tr("The interface language will change the next time you start zopana."));
    if (close) accept();
}
