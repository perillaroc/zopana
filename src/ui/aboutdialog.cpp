#include "aboutdialog.h"
#include "buildinfo.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
QWidget *overviewPage(const QString &mpvVersion)
{
    QString gitCommit = QString::fromLatin1(buildInfo.gitCommit);
    if (gitCommit.isEmpty())
        gitCommit = QStringLiteral("未知");
    else if (buildInfo.gitDirty)
        gitCommit += QStringLiteral("（有未提交改动）");

    const auto text = QStringLiteral("本地视频播放与画面细节观察\n\n"
                                     "Git 提交：%1\n构建时间：%2\n"
                                     "Qt Widgets %3 · %4\n图标：Lucide（ISC / Feather MIT）\n\n"
                                     "Copyright © 2026 perillaroc")
        .arg(gitCommit, QString::fromLatin1(buildInfo.buildTime), QString::fromLatin1(qVersion()),
             mpvVersion.isEmpty() ? QStringLiteral("libmpv（版本未知）") : mpvVersion);
    const auto html = text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"))
        + QStringLiteral("<br>项目主页 <a href=\"https://github.com/perillaroc/zopana\">github.com/perillaroc/zopana</a>");

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    auto *details = new QLabel(html);
    details->setObjectName("aboutDetails");
    details->setTextFormat(Qt::RichText);
    details->setWordWrap(true);
    details->setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::TextSelectableByKeyboard);
    details->setOpenExternalLinks(true);
    layout->addWidget(details);
    layout->addStretch();
    return page;
}

QString licenseContent(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text)
        ? QString::fromUtf8(file.readAll()) : QStringLiteral("无法读取许可文本。");
}

QPlainTextEdit *licenseView(const QString &name)
{
    auto *view = new QPlainTextEdit;
    view->setAccessibleName(name);
    view->setReadOnly(true);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    return view;
}

QWidget *thirdPartyPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *documents = new QComboBox;
    documents->setObjectName("thirdPartyDocuments");
    documents->setAccessibleName(QStringLiteral("第三方许可文档"));
    documents->addItem(QStringLiteral("组件与源码来源"), QStringLiteral(":/licenses/sources.txt"));
    documents->addItem(QStringLiteral("Qt · LGPL 3.0"), QStringLiteral(":/licenses/lgpl-3.0.txt"));
    documents->addItem(QStringLiteral("GNU GPL 3.0（Qt 许可材料）"), QStringLiteral(":/licenses/gpl-3.0.txt"));
    const auto mpvLicense = QStringLiteral(":/licenses/libmpv.txt");
    if (QFile::exists(mpvLicense))
        documents->addItem(QStringLiteral("libmpv"), mpvLicense);
    documents->addItem(QStringLiteral("Lucide / Feather"), QStringLiteral(":/licenses/lucide.txt"));
    auto *text = licenseView(QStringLiteral("第三方许可全文"));
    text->setObjectName("thirdPartyLicenseText");
    const auto readSelected = [documents, text] {
        text->setPlainText(licenseContent(documents->currentData().toString()));
    };
    QObject::connect(documents, &QComboBox::currentIndexChanged, text, readSelected);
    readSelected();
    layout->addWidget(documents);
    layout->addWidget(text);
    return page;
}
}

namespace AboutDialog {
void show(QWidget *parent, const QString &mpvVersion, Page initialPage)
{
    QDialog dialog(parent);
    dialog.setObjectName("aboutDialog");
    dialog.setWindowTitle(QStringLiteral("关于 zopana"));
    dialog.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    const QIcon icon(QStringLiteral(":/brand/zopana.svg"));
    dialog.setWindowIcon(icon);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 14, 16, 12);
    layout->setSpacing(12);
    auto *header = new QHBoxLayout;
    header->setSpacing(10);
    auto *logo = new QLabel;
    logo->setPixmap(icon.pixmap(QSize(40, 40), dialog.devicePixelRatioF()));
    header->addWidget(logo);
    auto *title = new QLabel(QStringLiteral("zopana %1").arg(QString::fromLatin1(buildInfo.version)));
    title->setObjectName("aboutTitle");
    auto headingFont = title->font();
    headingFont.setPointSizeF(16);
    headingFont.setBold(true);
    title->setFont(headingFont);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    header->addWidget(title, 1);
    layout->addLayout(header);

    auto *tabs = new QTabWidget;
    tabs->setObjectName("aboutTabs");
    tabs->addTab(overviewPage(mpvVersion), QStringLiteral("关于"));
    auto *license = licenseView(QStringLiteral("Apache License 2.0 全文"));
    license->setPlainText(licenseContent(QStringLiteral(":/licenses/zopana.txt")));
    tabs->addTab(license, QStringLiteral("项目许可"));
    auto *thirdParty = thirdPartyPage();
    tabs->addTab(thirdParty, QStringLiteral("第三方许可"));
    if (initialPage == Page::ThirdPartyLicenses)
        tabs->setCurrentWidget(thirdParty);
    layout->addWidget(tabs);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(700, 490);
    dialog.exec();
}
}
