#include "playbackdialogs.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"

#include <QCoreApplication>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

namespace PlaybackDialogs {
QString timestamp(double seconds)
{
    const auto milliseconds = qMax<qint64>(0, qRound64(seconds * 1000));
    const auto whole = milliseconds / 1000;
    return QStringLiteral("%1:%2:%3.%4").arg(whole / 3600, 2, 10, QLatin1Char('0'))
        .arg((whole / 60) % 60, 2, 10, QLatin1Char('0')).arg(whole % 60, 2, 10, QLatin1Char('0'))
        .arg(milliseconds % 1000, 3, 10, QLatin1Char('0'));
}

std::optional<double> parseTime(const QString &text)
{
    static const QRegularExpression syntax(QStringLiteral(R"(^\d+(?::\d{1,2}){0,2}(?:\.\d{1,3})?$)"));
    const auto clean = text.trimmed();
    if (!syntax.match(clean).hasMatch()) return {};
    const auto parts = clean.split(':');
    double total = 0;
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false; const double value = parts[i].toDouble(&ok);
        if (!ok || !std::isfinite(value) || (i > 0 && value >= 60)) return {};
        total = total * 60 + value;
    }
    return std::isfinite(total) ? std::optional(total) : std::nullopt;
}

std::optional<double> gotoTime(QWidget *parent, double position, double duration)
{
    QDialog dialog(parent); dialog.setObjectName("gotoTimeDialog"); dialog.setWindowTitle(QCoreApplication::translate("PlaybackDialogs", "Go to Time"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QCoreApplication::translate("PlaybackDialogs", "Enter hh:mm:ss, mm:ss or seconds. Fractional seconds are supported.")));
    auto *edit = new QLineEdit(timestamp(position)); edit->setObjectName("gotoTimeEdit");
    edit->setAccessibleName(QCoreApplication::translate("PlaybackDialogs", "Target time")); layout->addWidget(edit);
    layout->addWidget(new QLabel(QCoreApplication::translate("PlaybackDialogs", "Range: %1 – %2").arg(timestamp(0), timestamp(duration))));
    auto *error = new QLabel; error->setObjectName("gotoTimeError"); error->setWordWrap(true); layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); layout->addWidget(buttons);
    std::optional<double> result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const auto time = parseTime(edit->text());
        if (!time || *time > duration) { error->setText(QCoreApplication::translate("PlaybackDialogs", "Enter a valid time within the media duration.")); edit->setFocus(); return; }
        result = time; dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(450, 180); edit->selectAll(); edit->setFocus(); dialog.exec(); return result;
}

static void updateMediaInformation(QTableWidget &table, const Player &player)
{
    // Keep the same rows and selection when playback details change.
    const bool initial = table.rowCount() == 0;
    int row = 0;
    const auto section = [&](const QString &title) {
        if (initial) {
            table.insertRow(row);
            auto *heading = new QTableWidgetItem(title);
            heading->setFlags(Qt::ItemIsEnabled);
            auto font = table.font();
            font.setBold(true);
            heading->setFont(font);
            heading->setBackground(table.palette().brush(QPalette::AlternateBase));
            table.setItem(row, 0, heading);
            table.setSpan(row, 0, 1, table.columnCount());
        }
        ++row;
    };
    const auto field = [&](const QString &label, const QVariant &value) {
        if (initial) {
            table.insertRow(row);
            table.setItem(row, 0, new QTableWidgetItem(label));
            table.setItem(row, 1, new QTableWidgetItem);
        }
        const auto text = value.toString();
        table.item(row, 1)->setText(text.isEmpty() ? QCoreApplication::translate("PlaybackDialogs", "Unknown") : text);
        ++row;
    };

    const QFileInfo file(player.path());
    section(QCoreApplication::translate("PlaybackDialogs", "File and Container"));
    field(QCoreApplication::translate("PlaybackDialogs", "File"), player.path());
    field(QCoreApplication::translate("PlaybackDialogs", "Size (bytes)"), file.exists() ? QVariant(file.size()) : QVariant());
    field(QCoreApplication::translate("PlaybackDialogs", "Container"), player.mediaProperty("file-format"));

    const auto video = player.mediaProperty("video-params").toMap();
    section(QCoreApplication::translate("PlaybackDialogs", "Video"));
    field(QCoreApplication::translate("PlaybackDialogs", "Video codec/decoder"), player.mediaProperty("video-codec"));
    field(QCoreApplication::translate("PlaybackDialogs", "Video width"), video.value("w"));
    field(QCoreApplication::translate("PlaybackDialogs", "Video height"), video.value("h"));
    field(QCoreApplication::translate("PlaybackDialogs", "Container frame rate"), player.mediaProperty("container-fps"));

    section(QCoreApplication::translate("PlaybackDialogs", "Pixels and Color"));
    field(QCoreApplication::translate("PlaybackDialogs", "Pixel format"), video.value("pixelformat"));
    field(QCoreApplication::translate("PlaybackDialogs", "Color primaries"), video.value("primaries"));
    field(QCoreApplication::translate("PlaybackDialogs", "Transfer function"), video.value("gamma"));
    field(QCoreApplication::translate("PlaybackDialogs", "Color matrix"), video.value("colormatrix"));

    const auto audio = player.mediaProperty("audio-params").toMap();
    section(QCoreApplication::translate("PlaybackDialogs", "Audio"));
    field(QCoreApplication::translate("PlaybackDialogs", "Audio codec"), player.mediaProperty("audio-codec-name"));
    field(QCoreApplication::translate("PlaybackDialogs", "Sample rate"), audio.value("samplerate"));
    field(QCoreApplication::translate("PlaybackDialogs", "Channels"), audio.value("hr-channels"));

    section(QCoreApplication::translate("PlaybackDialogs", "Playback and Sync"));
    field(QCoreApplication::translate("PlaybackDialogs", "Speed"), player.mediaProperty("speed"));
    field(QCoreApplication::translate("PlaybackDialogs", "Audio Delay"), player.mediaProperty("audio-delay"));
    field(QCoreApplication::translate("PlaybackDialogs", "Subtitle Delay"), player.mediaProperty("sub-delay"));
}

void mediaInformation(QWidget *parent, const Player &player)
{
    QDialog dialog(parent);
    dialog.setObjectName("mediaInfoDialog");
    dialog.setWindowTitle(QCoreApplication::translate("PlaybackDialogs", "Media Information"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(0, 2);
    table->setObjectName("mediaInfoTable");
    table->setAccessibleName(QCoreApplication::translate("PlaybackDialogs", "Current media information"));
    table->setHorizontalHeaderLabels({QCoreApplication::translate("PlaybackDialogs", "Property"), QCoreApplication::translate("PlaybackDialogs", "Value")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setWordWrap(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 6);
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    layout->addWidget(table);

    const auto update = [table, &player] { updateMediaInformation(*table, player); };
    QObject::connect(&player, &Player::detailsChanged, &dialog, update);
    update();
    table->resizeColumnToContents(0);
    table->setColumnWidth(0, table->columnWidth(0) + 16);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(QSize(720, dialog.sizeHint().height()).boundedTo(dialog.screen()->availableGeometry().size() * .9));
    dialog.exec();
}

void shortcuts(QWidget *parent, const PlayerActions &actions)
{
    QDialog dialog(parent); dialog.setObjectName("shortcutsDialog"); dialog.setWindowTitle(QCoreApplication::translate("PlaybackDialogs", "Keyboard Shortcuts"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *explanation = new QLabel(QCoreApplication::translate("PlaybackDialogs",
        "Seek shortcuts also work on the progress bar. PageUp / PageDown move 10 seconds. Home / End jump to the start or end.\n"
        "Tab moves focus. Esc closes one layer at a time. Ctrl+scroll zooms, Ctrl+drag pans, and double-clicking the video plays or pauses.")
        + '\n' + QCoreApplication::translate("PlaybackDialogs",
            "Choose Zoom to Selection, then drag on the video. Esc cancels. Undo Selection Zoom restores the previous view.")
        + '\n' + QCoreApplication::translate("PlaybackDialogs",
            "In Control Window → Picture, click a detail or drag the box. Use the arrow keys on the map to fine-tune. Saved views switch positions without seeking.")
        + '\n' + QCoreApplication::translate("PlaybackDialogs",
            "Click Preview full frame to stay in the full view. Click again or press Esc to return. Hold for a quick look.")
        + '\n' + QCoreApplication::translate("PlaybackDialogs",
            "Actual Pixels keeps the window size. Pause, pin a frame, then step to another frame and choose Slide to Compare. Drag the divider or focus it and press Left or Right to move one pixel."));
    explanation->setObjectName("shortcutsExplanation");
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto *table = new QTableWidget(PlayerActions::Count, 4); table->setObjectName("shortcutsTable");
    table->setHorizontalHeaderLabels({QCoreApplication::translate("PlaybackDialogs", "Action"), QCoreApplication::translate("PlaybackDialogs", "Shortcut"), QCoreApplication::translate("PlaybackDialogs", "Scope"), QCoreApplication::translate("PlaybackDialogs", "Repeat")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(QCoreApplication::translate("PlaybackDialogs", "Current shortcuts")); table->verticalHeader()->hide();
    const auto defaults = actions.defaultBindings();
    for (int i = 0; i < PlayerActions::Count; ++i) {
        auto *action = actions.get(PlayerActions::Id(i)); QStringList keys;
        for (const auto &key : action->shortcuts()) keys.append(key.toString(QKeySequence::NativeText));
        const auto id = PlayerActions::Id(i);
        const auto scope = PlayerActions::isRelativeSeek(id)
            ? QCoreApplication::translate("PlaybackDialogs", "Video / Progress Bar") : PlayerActions::scopeLabel(PlayerActions::shortcutScope(action));
        const bool hold = id == PlayerActions::HoldFullView;
        const bool framing = hold || id == PlayerActions::ActualPixels || id == PlayerActions::CompareFrames
            || id == PlayerActions::ZoomToSelection || id == PlayerActions::UndoSelection
            || id == PlayerActions::SaveView1 || id == PlayerActions::RecallView1
            || id == PlayerActions::SaveView2 || id == PlayerActions::RecallView2;
        const bool menuOnly = !framing && id != PlayerActions::OrderRandom && defaults.value(action->objectName()).toStringList().isEmpty();
        const auto unassigned = menuOnly ? QCoreApplication::translate("PlaybackDialogs", "Menu only") : QCoreApplication::translate("PlaybackDialogs", "Unassigned");
        const QStringList columns{action->text(), keys.isEmpty() ? unassigned : keys.join(" / "),
            scope, hold ? QCoreApplication::translate("PlaybackDialogs", "While held") : action->autoRepeat() ? QCoreApplication::translate("PlaybackDialogs", "Yes") : QCoreApplication::translate("PlaybackDialogs", "No")};
        for (int column = 0; column < columns.size(); ++column) table->setItem(i, column, new QTableWidgetItem(columns[column]));
    }
    table->resizeColumnsToContents();
    for (int column = 0; column < 3; ++column)
        table->setColumnWidth(column, table->columnWidth(column) + 10);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close); layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(QSize(780, 620).boundedTo(dialog.screen()->availableGeometry().size() * .9));
    dialog.exec();
}
}
