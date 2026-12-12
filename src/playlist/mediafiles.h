#pragma once

#include <QStringList>

namespace MediaFiles {
const QStringList &mediaExtensions();
bool media(const QString &path);
bool video(const QString &path);
bool subtitle(const QString &path);
QString key(const QString &path);
}
