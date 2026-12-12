#pragma once

#include "settings/settingsstore.h"
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <stdexcept>

inline void setKeys(const SettingsStore &store, const QVariantMap &keys)
{
    if (!QDir().mkpath(QFileInfo(store.fileName()).absolutePath())) throw std::runtime_error("create profile");
    QSettings ini(store.fileName(), QSettings::IniFormat);
    for (auto it = keys.cbegin(); it != keys.cend(); ++it) ini.setValue(it.key(), it.value());
    ini.sync();
    if (ini.status() != QSettings::NoError) throw std::runtime_error("seed INI keys");
}

inline qlonglong schema(const SettingsStore &store)
{
    return QSettings(store.fileName(), QSettings::IniFormat).value("schemaVersion").toLongLong();
}
