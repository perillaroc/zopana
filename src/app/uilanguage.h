#pragma once

#include "settings/preferences.h"
#include <QLocale>
#include <QTranslator>

class UiTranslations final
{
public:
    explicit UiTranslations(UiLanguage preference, const QString &directory = QStringLiteral(":/i18n"));
    UiLanguage active() const { return active_; }
    static UiLanguage resolve(UiLanguage preference, const QStringList &languages = QLocale::system().uiLanguages());

private:
    UiLanguage active_;
    QTranslator qt_, application_;
};
