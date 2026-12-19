#include "playbackdialogs.h"
#include "playback/player.h"
#include "ui/actions/playeractions.h"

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
    QDialog dialog(parent); dialog.setObjectName("gotoTimeDialog"); dialog.setWindowTitle(QStringLiteral("跳转时间"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(QStringLiteral("输入时:分:秒、分:秒或秒数，可带毫秒小数。")));
    auto *edit = new QLineEdit(timestamp(position)); edit->setObjectName("gotoTimeEdit");
    edit->setAccessibleName(QStringLiteral("目标时间")); layout->addWidget(edit);
    layout->addWidget(new QLabel(QStringLiteral("范围：%1 — %2").arg(timestamp(0), timestamp(duration))));
    auto *error = new QLabel; error->setObjectName("gotoTimeError"); error->setWordWrap(true); layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); layout->addWidget(buttons);
    std::optional<double> result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const auto time = parseTime(edit->text());
        if (!time || *time > duration) { error->setText(QStringLiteral("请输入有效时间，且不超过媒体总时长。")); edit->setFocus(); return; }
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
        table.item(row, 1)->setText(text.isEmpty() ? QStringLiteral("未知") : text);
        ++row;
    };

    const QFileInfo file(player.path());
    section(QStringLiteral("文件与容器"));
    field(QStringLiteral("文件"), player.path());
    field(QStringLiteral("大小（字节）"), file.exists() ? QVariant(file.size()) : QVariant());
    field(QStringLiteral("容器"), player.mediaProperty("file-format"));

    const auto video = player.mediaProperty("video-params").toMap();
    section(QStringLiteral("视频"));
    field(QStringLiteral("视频编码/解码器"), player.mediaProperty("video-codec"));
    field(QStringLiteral("视频宽度"), video.value("w"));
    field(QStringLiteral("视频高度"), video.value("h"));
    field(QStringLiteral("容器帧率"), player.mediaProperty("container-fps"));

    section(QStringLiteral("像素与色彩"));
    field(QStringLiteral("像素格式"), video.value("pixelformat"));
    field(QStringLiteral("色彩基色"), video.value("primaries"));
    field(QStringLiteral("传递函数"), video.value("gamma"));
    field(QStringLiteral("色彩矩阵"), video.value("colormatrix"));

    const auto audio = player.mediaProperty("audio-params").toMap();
    section(QStringLiteral("音频"));
    field(QStringLiteral("音频编码"), player.mediaProperty("audio-codec-name"));
    field(QStringLiteral("采样率"), audio.value("samplerate"));
    field(QStringLiteral("声道"), audio.value("hr-channels"));

    section(QStringLiteral("播放与同步"));
    field(QStringLiteral("倍速"), player.mediaProperty("speed"));
    field(QStringLiteral("音频延迟"), player.mediaProperty("audio-delay"));
    field(QStringLiteral("字幕延迟"), player.mediaProperty("sub-delay"));
}

void mediaInformation(QWidget *parent, const Player &player)
{
    QDialog dialog(parent);
    dialog.setObjectName("mediaInfoDialog");
    dialog.setWindowTitle(QStringLiteral("媒体信息"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *table = new QTableWidget(0, 2);
    table->setObjectName("mediaInfoTable");
    table->setAccessibleName(QStringLiteral("当前媒体实际信息"));
    table->setHorizontalHeaderLabels({QStringLiteral("属性"), QStringLiteral("实际值")});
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
    QDialog dialog(parent); dialog.setObjectName("shortcutsDialog"); dialog.setWindowTitle(QStringLiteral("快捷键帮助"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *explanation = new QLabel(QStringLiteral("定位步长快捷键也可在进度条上使用。进度条的 PageUp / PageDown 移动 10 秒，Home / End 跳到开头或结尾。\nTab 切换焦点，Esc 每次关闭一层，Ctrl+滚轮缩放，Ctrl+左键拖动画面，双击视频区播放或暂停。"));
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto *table = new QTableWidget(PlayerActions::Count, 4); table->setObjectName("shortcutsTable");
    table->setHorizontalHeaderLabels({QStringLiteral("操作"), QStringLiteral("快捷键"), QStringLiteral("作用域"), QStringLiteral("允许长按")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(QStringLiteral("当前快捷键")); table->verticalHeader()->hide();
    const auto defaults = actions.defaultBindings();
    for (int i = 0; i < PlayerActions::Count; ++i) {
        auto *action = actions.get(PlayerActions::Id(i)); QStringList keys;
        for (const auto &key : action->shortcuts()) keys.append(key.toString(QKeySequence::NativeText));
        const auto id = PlayerActions::Id(i);
        const auto scope = PlayerActions::isRelativeSeek(id)
            ? QStringLiteral("观看 / 进度条") : PlayerActions::scopeLabel(PlayerActions::shortcutScope(action));
        const bool hold = id == PlayerActions::HoldFullView;
        const bool menuOnly = !hold && id != PlayerActions::OrderRandom && defaults.value(action->objectName()).toStringList().isEmpty();
        const auto unassigned = menuOnly ? QStringLiteral("菜单入口") : QStringLiteral("未分配");
        const QStringList columns{action->text(), keys.isEmpty() ? unassigned : keys.join(" / "),
            scope, hold ? QStringLiteral("按住生效") : action->autoRepeat() ? QStringLiteral("是") : QStringLiteral("否")};
        for (int column = 0; column < columns.size(); ++column) table->setItem(i, column, new QTableWidgetItem(columns[column]));
    }
    table->resizeColumnsToContents(); table->horizontalHeader()->setStretchLastSection(true); layout->addWidget(table);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close); layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(780, 570); dialog.exec();
}
}
