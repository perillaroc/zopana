#include "mediafiles.h"

#include <QFileInfo>

namespace MediaFiles {
static const QStringList &videoExtensions()
{
    static const QStringList extensions{"mkv", "mp4",  "mov",  "avi", "webm", "m4v",
                                        "ts",  "m2ts", "mpeg", "mpg", "wmv",  "flv"};
    return extensions;
}
const QStringList &mediaExtensions()
{
    static const QStringList extensions =
        videoExtensions() + QStringList{"m4a", "mp3", "flac", "wav", "ogg", "opus", "aac", "wma"};
    return extensions;
}
bool media(const QString &path)
{
    return mediaExtensions().contains(QFileInfo(path).suffix().toLower());
}
bool video(const QString &path)
{
    return videoExtensions().contains(QFileInfo(path).suffix().toLower());
}
bool subtitle(const QString &path)
{
    return QStringList{"srt", "ass", "ssa", "vtt"}.contains(QFileInfo(path).suffix().toLower());
}
QString key(const QString &path)
{
    const QFileInfo file(path);
    const QString canonical = file.canonicalFilePath();
    return (canonical.isEmpty() ? file.absoluteFilePath() : canonical).toCaseFolded();
}
}
