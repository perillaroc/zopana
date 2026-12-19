#include "aboutdialog.h"
#include "buildinfo.h"

#include <QCoreApplication>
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
        gitCommit = QCoreApplication::translate("AboutDialog", "Unknown");
    else if (buildInfo.gitDirty)
        gitCommit = QCoreApplication::translate("AboutDialog", "%1 (uncommitted changes)").arg(gitCommit);

    const auto text = QCoreApplication::translate("AboutDialog", "Local video playback and frame inspection\n\nGit commit: %1\nBuild time: %2\nQt Widgets %3 · %4\nIcons: Lucide (ISC / Feather MIT)\n\nCopyright © 2026 perillaroc")
        .arg(gitCommit, QString::fromLatin1(buildInfo.buildTime), QString::fromLatin1(qVersion()),
             mpvVersion.isEmpty() ? QCoreApplication::translate("AboutDialog", "libmpv (unknown version)") : mpvVersion);
    const auto html = text.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>"))
        + QCoreApplication::translate("AboutDialog", "<br>Project home <a href=\"https://github.com/perillaroc/zopana\">github.com/perillaroc/zopana</a>");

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
        ? QString::fromUtf8(file.readAll()) : QCoreApplication::translate("AboutDialog", "Could not read the license text.");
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
    documents->setAccessibleName(QCoreApplication::translate("AboutDialog", "Third-party license documents"));
    documents->addItem(QCoreApplication::translate("AboutDialog", "Components and Sources"), QStringLiteral(":/licenses/sources.txt"));
    documents->addItem(QStringLiteral("Qt · LGPL 3.0"), QStringLiteral(":/licenses/lgpl-3.0.txt"));
    documents->addItem(QCoreApplication::translate("AboutDialog", "GNU GPL 3.0 (Qt license materials)"), QStringLiteral(":/licenses/gpl-3.0.txt"));
    const auto mpvLicense = QStringLiteral(":/licenses/libmpv.txt");
    if (QFile::exists(mpvLicense))
        documents->addItem(QStringLiteral("libmpv"), mpvLicense);
    documents->addItem(QStringLiteral("Lucide / Feather"), QStringLiteral(":/licenses/lucide.txt"));
    auto *text = licenseView(QCoreApplication::translate("AboutDialog", "Full third-party license text"));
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
void show(QWidget *parent, const QString &mpvVersion)
{
    QDialog dialog(parent);
    dialog.setObjectName("aboutDialog");
    dialog.setWindowTitle(QCoreApplication::translate("AboutDialog", "About zopana"));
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
    tabs->addTab(overviewPage(mpvVersion), QCoreApplication::translate("AboutDialog", "About"));
    auto *license = licenseView(QCoreApplication::translate("AboutDialog", "Full Apache License 2.0 text"));
    license->setPlainText(licenseContent(QStringLiteral(":/licenses/zopana.txt")));
    tabs->addTab(license, QCoreApplication::translate("AboutDialog", "Project License"));
    tabs->addTab(thirdPartyPage(), QCoreApplication::translate("AboutDialog", "Third-Party Licenses"));
    layout->addWidget(tabs);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(QCoreApplication::translate("AboutDialog", "Close"));
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(700, 490);
    dialog.exec();
}
}
