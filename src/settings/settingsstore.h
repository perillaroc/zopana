#pragma once

#include "preferences.h"
#include <QFuture>
#include <functional>

class SettingsStore
{
public:
    explicit SettingsStore(QString directory = {}, std::function<void()> beforeWrite = {});
    static void setApplicationIdentity();
    Preferences load();
    bool save(const Preferences &preferences);
    QFuture<QString> saveInBackground(const Preferences &preferences) const;
    bool finishSave(QString error);
    QString fileName() const { return directory_ + "/settings.ini"; }
    QString error() const;
    bool needsWrite() const { return needsWrite_; }
private:
    QString write(const Preferences &preferences) const;
    QString directory_, error_;
    std::function<void()> beforeWrite_;
    bool needsWrite_ = false, readError_ = false;
};
