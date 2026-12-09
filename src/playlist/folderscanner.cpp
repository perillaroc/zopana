#include "folderscanner.h"
#include "playlistmodel.h"
#include <QCollator>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QRegularExpression>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <optional>

namespace {
struct ScanResult { QStringList paths; int ignored = 0; };

struct SeriesKey {
    QString prefix, suffix;
    int season; // -2 for plain numbering, -1 for an episode without a season.
    bool operator==(const SeriesKey &) const = default;
};

QString namePart(QString part)
{
    static const QRegularExpression separators(QStringLiteral(R"([\s._-]+)"));
    return part.replace(separators, QStringLiteral(" ")).trimmed();
}

std::optional<SeriesKey> seriesKey(const QFileInfo &file)
{
    const QString stem = file.completeBaseName().normalized(QString::NormalizationForm_KC).toCaseFolded();
    static const QRegularExpression episode(QStringLiteral(
        R"((?<![a-z0-9])s([0-9]{1,2})[\s._-]*e[0-9]{1,4}(?![0-9])|(?<![a-z0-9])ep?[\s._-]*[0-9]{1,4}(?![0-9])|第\s*[0-9]{1,4}\s*集)"));
    const auto labeled = episode.match(stem);
    if (labeled.hasMatch()) {
        const QString prefix = namePart(stem.left(labeled.capturedStart()));
        const bool hasTitle = std::any_of(prefix.cbegin(), prefix.cend(), [](QChar c) { return c.isLetterOrNumber(); });
        // A shared title before the marker permits different episode titles after it.
        // When the marker comes first, retain the suffix to distinguish unrelated shows.
        const QString suffix = hasTitle ? QString{} : namePart(stem.mid(labeled.capturedEnd()));
        return SeriesKey{prefix, suffix, labeled.hasCaptured(1) ? labeled.captured(1).toInt() : -1};
    }

    // Consume technical tokens first. Only the final alternative captures an index.
    static const QRegularExpression tokens(QStringLiteral(
        R"([0-9]+\s*[x×]\s*[0-9]+)"
        // Year, date or camera timestamp, e.g. 2026, 2026-12-01 or 20261201_123456.
        R"(|(?<![0-9])(?:18|19|20)[0-9]{2}(?:[._-]?(?:0[1-9]|1[0-2])(?:[._-]?(?:0[1-9]|[12][0-9]|3[01])(?:[ t._-]?[0-2][0-9](?:[:.-]?[0-5][0-9]){2})?)?)?(?![0-9]))"
        R"(|[0-9]+\s*(?:[pik]|fps|hz|bits?|ch)(?![a-z])|[0-9]+\s*[年季])"
        R"(|(?<![a-z0-9])(?:[hx][._-]?26[3456]|vp[89]|av1|hdr10|mpeg[._-]?[124])(?![a-z0-9]))"
        R"(|(?<![a-z0-9])(?:s|season|timestamp|unix)[ ._-]*[0-9]+|([0-9]+))"));
    std::optional<SeriesKey> key;
    auto matches = tokens.globalMatch(stem);
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (!match.hasCaptured(1)) continue;
        if (key) return {}; // Two plausible indices in an unlabeled name are ambiguous.
        key = SeriesKey{namePart(stem.left(match.capturedStart())), namePart(stem.mid(match.capturedEnd())), -2};
    }
    return key;
}
}

void FolderScanner::cancel()
{
    if (!active_) return;
    active_->store(true); active_.reset(); emit busyChanged(false); emit canceled();
}
void FolderScanner::start(const QString &directory)
{
    scan({directory}, Scope::Media);
}

void FolderScanner::startDrop(const QStringList &paths)
{
    scan(paths, Scope::DroppedVideos);
}

void FolderScanner::startRelated(const QString &videoPath, bool allVideos)
{
    const QFileInfo video(videoPath);
    scan({video.absolutePath()}, allVideos ? Scope::AllVideos : Scope::SimilarVideos, video.absoluteFilePath());
}

void FolderScanner::scan(const QStringList &paths, Scope scope, const QString &videoPath)
{
    cancel();
    auto token = std::make_shared<std::atomic_bool>(false); active_ = token; emit busyChanged(true);
    auto *watcher = new QFutureWatcher<ScanResult>(this);
    connect(watcher, &QFutureWatcher<ScanResult>::finished, this, [this, token, watcher] {
        if (active_ == token) { const auto result = watcher->result(); active_.reset(); emit busyChanged(false); emit completed(result.paths, result.ignored); }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([paths, scope, videoPath, token] {
        ScanResult result;
        std::optional<SeriesKey> anchor;
        if (scope == Scope::AllVideos || scope == Scope::SimilarVideos) {
            const QFileInfo video(videoPath);
            if (!MediaFiles::video(videoPath) || !video.isFile() || !video.isReadable()) return result;
            if (scope == Scope::SimilarVideos) {
                anchor = seriesKey(video);
                if (!anchor) {
                    result.paths.append(videoPath);
                    return result;
                }
            }
        }
        const QLocale locale;
        QCollator collator(locale.language() == QLocale::C ? QLocale(QLocale::English) : locale);
        collator.setNumericMode(true); collator.setCaseSensitivity(Qt::CaseInsensitive);
        const auto naturalOrder = [&](const QString &left, const QString &right) {
            const int comparison = collator.compare(QFileInfo(left).fileName(), QFileInfo(right).fileName());
            return comparison ? comparison < 0 : left < right;
        };
        for (const auto &input : paths) {
            if (token->load()) break;
            if (scope == Scope::DroppedVideos && !QFileInfo(input).isDir()) {
                result.paths.append(input);
                continue;
            }
            QStringList files;
            QDirIterator iterator(input, QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::NoIteratorFlags);
            while (!token->load() && iterator.hasNext()) {
                const QString path = iterator.next();
                const bool supported = scope == Scope::Media ? MediaFiles::media(path) : MediaFiles::video(path);
                const auto file = iterator.fileInfo();
                if (supported && file.isReadable() && (!anchor || seriesKey(file) == anchor))
                    files.append(path);
                else
                    ++result.ignored;
            }
            if (token->load()) break;
            std::stable_sort(files.begin(), files.end(), naturalOrder);
            result.paths.append(files);
        }
        return result;
    }));
}
