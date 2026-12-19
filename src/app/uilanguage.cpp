#include "uilanguage.h"
#include <QCoreApplication>
#include <QDebug>

UiLanguage UiTranslations::resolve(UiLanguage preference, const QStringList &languages)
{
    if (preference != UiLanguage::System) return preference;
    for (const auto &language : languages) {
        const auto tag = language.toLower();
        if (tag == "en" || tag.startsWith("en-")) return UiLanguage::English;
        // Qt also appends a bare "zh" for traditional Chinese locales.
        if (tag == "zh-cn" || tag == "zh-sg" || tag == "zh-hans" || tag.startsWith("zh-hans-"))
            return UiLanguage::SimplifiedChinese;
    }
    return UiLanguage::English;
}

UiTranslations::UiTranslations(UiLanguage preference, const QString &directory)
    : active_(resolve(preference))
{
    if (active_ == UiLanguage::SimplifiedChinese) {
        if (application_.load(directory + "/zopana_zh_CN.qm")) {
            if (qt_.load(directory + "/qtbase_zh_CN.qm"))
                QCoreApplication::installTranslator(&qt_);
            else
                qWarning("Missing Qt Simplified Chinese translations");
        } else {
            qWarning("Missing Simplified Chinese translations, falling back to English");
            active_ = UiLanguage::English;
        }
    }
    if (active_ == UiLanguage::English && !application_.load(directory + "/zopana_en.qm"))
        qWarning("Missing English plural forms");
    if (!application_.isEmpty()) QCoreApplication::installTranslator(&application_);
}
