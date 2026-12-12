#include "checks.h"
#include "playlist/playlistfile.h"
#include <QFile>

static QByteArray contents(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("read playlist");
    return file.readAll();
}

void runChecks(const QDir &output)
{
    if (!output.mkdir("lists") || !output.mkdir("media")) throw std::runtime_error("create playlist directories");
    const auto append = output.filePath("lists/append.m3u8");
    const auto c = output.filePath(QStringLiteral("media/#追加 C.mp4"));
    QFile fixture(append);
    if (!fixture.open(QIODevice::WriteOnly) ||
        fixture.write(QStringLiteral("../media/开场 A.mp4\n../media/missing file.mp4\n../media/#追加 C.mp4\n").toUtf8()) < 0)
        throw std::runtime_error("write playlist");
    fixture.close();
    const auto parsed = PlaylistFile::read(append);
    check(parsed.error.isEmpty() && parsed.paths.size() == 3 && parsed.paths.last() == c, "mixed append resolves the new path with a literal hash character");
    check(PlaylistFile::write(output.filePath("media/leading.m3u8"), {c}).isEmpty()
        && contents(output.filePath("media/leading.m3u8")).contains("./#")
        && PlaylistFile::read(output.filePath("media/leading.m3u8")).paths == QStringList{c}, "export round-trips a relative name beginning with a comment character");
}
